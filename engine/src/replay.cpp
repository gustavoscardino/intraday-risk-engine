#include "risk/replay.hpp"
#include "risk/garch.hpp"
#include "risk/distributions.hpp"
#include "risk/ewma.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

namespace risk {
namespace {
using Clock = std::chrono::steady_clock;

// Keep the model order in sync with Forecast::quantile. Only the fixed, unscaled
// EWMA with lambda 0.94 qualifies as the RiskMetrics reference.
std::string model_name(const ReplayConfig& cfg, bool diurnal, std::size_t m) {
    if (m == model::Caviar)
        return "Realized-CAViaR";
    if (m == model::EwmaNormal)
        return !diurnal && !cfg.estimate_lambda && cfg.ewma_lambda == .94 ? "EWMA-N (ref)" : "EWMA-N";
    if (m == model::EwmaT)
        return "EWMA-t";
    return "GARCH-t";
}

double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::nano>(Clock::now() - start).count();
}

std::size_t session_at(const ReplayInput& in, std::int64_t time) {
    return static_cast<std::size_t>(
        std::upper_bound(in.session_starts.begin(), in.session_starts.end(), time) -
        in.session_starts.begin() - 1);
}

struct BaselineState {
    double variance = 0.0;
    double lambda = .94;
    garch::GarchFilter garch;
    double student_tail = 0;
    double ewma_nu = 8, ewma_t_tail = 0;  // EWMA-t: unit-variance t quantile on the EWMA sigma

    double ewma_quantile(double tail, double scale) const { return tail * std::sqrt(variance) * scale; }

    double garch_quantile(double scale) const {
        return (garch.mean() + student_tail * std::sqrt(garch.variance())) * scale;
    }
};

// Lambda estimation and Student-t residuals must start from the same observations.
struct EwmaSeed {
    std::size_t burn;
    double variance;
};

std::optional<EwmaSeed> ewma_seed(const std::vector<double>& y) {
    const std::size_t n = y.size(), burn = std::min(n / 2, std::max<std::size_t>(n / 4, 11));
    double squares = 0;
    std::size_t k = 0;
    for (std::size_t i = 0; i < burn; ++i)
        if (std::isfinite(y[i])) {
            squares += y[i] * y[i];
            ++k;
        }
    if (k < 10 || !(squares > 0))
        return std::nullopt;
    return EwmaSeed{burn, squares / static_cast<double>(k)};
}

// Standardize each return before updating the variance. This gives the EWMA-t
// fit the same one-step predictions used to estimate lambda.
std::vector<double> ewma_residuals(const std::vector<double>& y, double lambda,
                                   const std::optional<EwmaSeed>& seed) {
    if (!seed)
        return {};
    double v = seed->variance;
    std::vector<double> u;
    for (std::size_t i = seed->burn; i < y.size(); ++i) {
        if (!std::isfinite(y[i]))
            continue;
        u.push_back(y[i] / std::sqrt(v));
        v = lambda * v + (1 - lambda) * y[i] * y[i];
    }
    return u;
}

struct BenchStats {
    double mean = 0, p50 = 0, p95 = 0, p99 = 0;
    std::size_t updates = 0;
};

// Times `step` (one forecast's model work) in batches, so the clock resolution and overhead
// (100 ns on Windows) are spread over `batch` updates. Percentiles are over batch means.
template <class Step>
BenchStats time_batches(std::size_t ops, std::size_t batch, std::size_t min_updates, Step&& step) {
    BenchStats stats;
    if (ops == 0 || batch == 0)
        return stats;
    volatile double sink = 0;
    for (std::size_t i = 0; i < ops; ++i)
        sink = sink + step(i);  // warm-up pass
    std::vector<double> per_update;
    double total_ns = 0;
    std::size_t k = 0;
    while (stats.updates < min_updates || per_update.size() < 5) {
        const auto start = Clock::now();
        double acc = 0;
        for (std::size_t j = 0; j < batch; ++j) {
            acc += step(k);
            if (++k == ops)
                k = 0;
        }
        const double ns = elapsed(start);
        sink = sink + acc;
        per_update.push_back(ns / static_cast<double>(batch));
        total_ns += ns;
        stats.updates += batch;
    }
    std::sort(per_update.begin(), per_update.end());
    auto pct = [&](double q) {
        return per_update[static_cast<std::size_t>(q * static_cast<double>(per_update.size() - 1))];
    };
    stats.mean = total_ns / static_cast<double>(stats.updates);
    stats.p50 = pct(.5);
    stats.p95 = pct(.95);
    stats.p99 = pct(.99);
    return stats;
}

void validate(const ReplayInput& in, const ReplayConfig& cfg) {
    if (cfg.ewma_max_iterations <= 0)
        throw std::invalid_argument("EWMA iteration limit must be positive");
    if (in.windows.empty() || in.session_starts.empty() || in.training_sessions == 0)
        throw std::invalid_argument("replay needs windows, sessions and a positive training window");
    if (!std::isfinite(cfg.exposure) || !std::isfinite(cfg.confidence) || cfg.confidence <= .5 ||
        cfg.confidence >= 1 || !std::isfinite(cfg.ewma_lambda) || cfg.ewma_lambda <= 0 ||
        cfg.ewma_lambda >= 1)
        throw std::invalid_argument("invalid exposure, confidence or EWMA lambda");
    if (!std::is_sorted(in.session_starts.begin(), in.session_starts.end()) ||
        std::adjacent_find(in.session_starts.begin(), in.session_starts.end()) !=
            in.session_starts.end() ||
        in.session_starts.front() > in.windows.front().forecast_time)
        throw std::invalid_argument("invalid session boundaries");
    std::int64_t last = 0;
    for (const auto& w : in.windows) {
        if (w.forecast_time < last || w.target_time - w.forecast_time != bar_seconds ||
            std::isinf(w.observation.aggregate_return) || std::isinf(w.observation.realized_variance) ||
            (std::isfinite(w.observation.aggregate_return) !=
             std::isfinite(w.observation.realized_variance)) ||
            (w.target_slot < 0 && !std::isfinite(w.observation.aggregate_return)) ||
            w.observation.realized_variance < 0 || std::isinf(w.observation.target_return))
            throw std::invalid_argument("invalid replay window");
        last = w.target_time;
    }
    if (!in.return_slots.empty() &&
        (in.return_slots.size() != in.returns.size() || in.bars_per_day <= 0))
        throw std::invalid_argument("return slots are inconsistent with the return grid");
    if (!in.return_confirmations.empty() && in.return_confirmations.size() != in.returns.size())
        throw std::invalid_argument("return confirmation grid is inconsistent");
    if (in.return_times.size() != in.returns.size() || (cfg.compare && in.returns.empty()) ||
        (!in.return_times.empty() && in.return_times.front() < in.session_starts.front()))
        throw std::invalid_argument("return grid is absent or inconsistent");
    last = -1;
    for (std::size_t i = 0; i < in.return_times.size(); ++i) {
        if (in.return_times[i] <= last || std::isinf(in.returns[i]))
            throw std::invalid_argument("invalid return grid");
        last = in.return_times[i];
    }
}
}  // namespace

double position_var(double exposure, double q) {
    if (!std::isfinite(exposure) || !std::isfinite(q) || q > 0)
        throw std::invalid_argument("invalid signed position quantile");
    const double value = exposure < 0 ? -exposure * std::expm1(-q) : -exposure * std::expm1(q);
    if (!std::isfinite(value))
        throw std::overflow_error("monetary VaR overflow");
    return value;
}

namespace {
class Replay {
public:
    Replay(const ReplayInput& input, const ReplayConfig& config) : in(input), cfg(config) {}

    ReplayResult run() {
        const auto first =
            std::lower_bound(in.windows.begin(), in.windows.end(), in.cutoff,
                             [](const Window& w, std::int64_t t) { return w.forecast_time < t; });
        if (first == in.windows.end())
            throw std::invalid_argument("no out-of-sample forecasts");

        result.diurnal = cfg.diurnal && !in.return_slots.empty() && in.bars_per_day > 0;
        for (const auto& w : in.windows)
            if (w.confirmed_at > 0 && std::isfinite(w.observation.aggregate_return))
                catch_up.push_back(&w);

        std::size_t previous_session = std::numeric_limits<std::size_t>::max();
        std::optional<caviar::Filter> opening_caviar;
        BaselineState opening_baselines;
        auto settled = first;
        // Advance the corrected history only after all overdue rows have arrived.
        // Never replace a forecast already issued on a partial session.
        auto recover = [&](auto until) {
            while (settled != until) {
                apply_confirmations(settled->forecast_time);
                process_window(*settled++, false);
            }
        };
        for (auto it = first; it != in.windows.end(); ++it) {
            const auto& w = *it;
            const auto session = session_at(in, w.forecast_time);
            const auto view = in.arrival_views.find(w.forecast_time);
            if (view == in.arrival_views.end())
                recover(it);
            if (!caviar || (cfg.refit == RefitSchedule::Daily && session != previous_session)) {
                const auto end = caviar ? in.session_starts[session] - 1 : in.cutoff;
                if (caviar && cfg.compare)
                    advance_baselines(end);
                calibrate(session, w.forecast_time, end);
            }
            if (!in.arrival_views.empty() && session != previous_session) {
                apply_confirmations(w.forecast_time);
                if (cfg.compare)
                    advance_baselines(w.forecast_time);
                opening_caviar = caviar;
                opening_baselines = baselines;
            }
            previous_session = session;

            if (view != in.arrival_views.end()) {
                result.forecasts.push_back(as_of(view->second, *opening_caviar, opening_baselines));
            } else {
                apply_confirmations(w.forecast_time);
                process_window(w);
                settled = it + 1;
            }
        }

        recover(in.windows.end());
        const auto timings = benchmark();
        evaluate(timings);
        return std::move(result);
    }

private:
    const ReplayInput& in;
    const ReplayConfig& cfg;
    ReplayResult result;
    const double sign = cfg.exposure < 0 ? -1.0 : 1.0;
    const double tau = 1 - cfg.confidence;
    const double normal_tail = math::norm_ppf(tau);

    std::optional<caviar::Filter> caviar;
    BaselineState baselines;
    std::vector<double> profile;
    std::size_t return_cursor = 0;

    std::optional<std::pair<std::size_t, BaselineState>> pending_return;
    std::vector<const Window*> catch_up;
    std::size_t next_catch_up = 0;

    // Save the range of returns consumed at each step for the latency benchmark.
    std::vector<std::pair<std::size_t, std::size_t>> consumed;
    std::vector<const Window*> caviar_updates;

    // Remove the time-of-day pattern before updating the baseline models.
    // Restore the target slot's scale when converting a prediction to VaR.
    double factor_at(std::size_t j) const {
        if (profile.empty())
            return 1.0;
        const int slot = in.return_slots[j];
        return slot >= 0 && static_cast<std::size_t>(slot) < profile.size()
                   ? profile[static_cast<std::size_t>(slot)]
                   : 1.0;
    }

    double target_factor(std::int64_t forecast_time, int target_slot) const {
        if (profile.empty())
            return 1.0;
        if (target_slot >= 0)
            return profile.at(static_cast<std::size_t>(target_slot));
        const auto it = std::lower_bound(in.return_times.begin(), in.return_times.end(), forecast_time);
        if (it == in.return_times.end() || *it != forecast_time)
            return 1.0;
        const int slot = in.return_slots[static_cast<std::size_t>(it - in.return_times.begin())] + 1;
        return slot >= 1 && static_cast<std::size_t>(slot) < profile.size()
                   ? profile[static_cast<std::size_t>(slot)]
                   : 1.0;
    }

    std::int64_t confirmation_at(std::size_t j) const {
        return in.return_confirmations.empty() ? std::int64_t{0} : in.return_confirmations[j];
    }

    std::pair<std::size_t, std::size_t> advance_baselines(std::int64_t through) {
        // Before confirmation, propagate a missing return. On confirmation, restore the
        // state before that observation and replay through the current bar.
        if (pending_return && confirmation_at(pending_return->first) <= through) {
            return_cursor = pending_return->first;
            baselines = pending_return->second;
            pending_return.reset();
        }
        const auto begin = return_cursor;
        while (return_cursor < in.returns.size() && in.return_times[return_cursor] <= through) {
            const auto j = return_cursor++;
            auto& state = baselines;
            const bool pending = confirmation_at(j) > through;
            if (pending)
                pending_return.emplace(j, state);
            double r = pending ? std::nan("") : sign * in.returns[j] / factor_at(j);
            state.variance = ewma::update_variance(state.variance, r, state.lambda);
            state.garch.update(r);
        }
        return std::pair{begin, return_cursor};
    }

    // The fit takes effect at the forecast time. Only information available by
    // the training cutoff can enter it, even when the data file has later prices.
    void calibrate(std::size_t session, std::int64_t effective, std::int64_t end) {
        Calibration record;
        record.effective_time = effective;
        record.training_end = end;
        const std::size_t start_session =
            session > in.training_sessions ? session - in.training_sessions : 0;
        record.training_start = in.session_starts[start_session];

        const auto begin =
            std::lower_bound(in.return_times.begin(), in.return_times.end(), record.training_start);
        const auto stop =
            std::upper_bound(in.return_times.begin(), in.return_times.end(), record.training_end);
        if (result.diurnal) {
            std::vector<double> rows;
            std::vector<int> slots;
            for (auto it = begin; it != stop; ++it) {
                const auto j = static_cast<std::size_t>(it - in.return_times.begin());
                if (in.return_slots[j] >= 0) {
                    rows.push_back(in.returns[j]);
                    slots.push_back(in.return_slots[j]);
                }
            }
            profile = ewma::diurnal_profile(in.bars_per_day, rows, slots);
            record.diurnal = profile;
        }

        fit_caviar(record);
        if (cfg.compare)
            fit_baselines(record, begin, stop);
        result.calibrations.push_back(std::move(record));
    }

    caviar::Observation features(const Window& w) const {
        auto row = w.observation;
        if (profile.empty() || !std::isfinite(row.aggregate_return))
            return row;
        if (!w.segment_count)
            throw std::invalid_argument("diurnal adjustment requires window returns");
        row.aggregate_return = row.realized_variance = 0;
        for (std::size_t i = 0; i < w.segment_count; ++i) {
            const auto& part = w.segments.at(i);
            double scale = profile.at(part.last_slot);
            // A merged return retains its duration. Remove only the RMS seasonal factor.
            if (part.first_slot != part.last_slot) {
                double squares = 0;
                for (int k = part.first_slot; k <= part.last_slot; ++k)
                    squares += profile.at(k) * profile.at(k);
                scale = std::sqrt(squares / (part.last_slot - part.first_slot + 1));
            }
            const double r = part.value / scale;
            row.aggregate_return += r;
            row.realized_variance += r * r;
        }
        return row;
    }

    void fit_caviar(Calibration& record) {
        const auto end = record.training_end;
        std::vector<caviar::Observation> training;
        for (const auto& w : in.windows) {
            if (w.forecast_time >= record.effective_time)
                break;
            if (w.forecast_time < record.training_start || w.confirmed_at > end ||
                !std::isfinite(w.observation.aggregate_return))
                continue;
            auto row = features(w);

            // Keep known features even if the target has not closed yet.
            row.target_return = w.target_time <= end
                                    ? sign * row.target_return / target_factor(w.forecast_time, w.target_slot)
                                    : std::nan("");
            training.push_back(row);
        }

        auto start = Clock::now();
        try {
            auto options = cfg.fit_options;
            options.tau = tau;
            if (caviar)
                options.warm_start = result.calibrations.back().caviar.params;
            record.caviar = caviar::fit(training, options);
            caviar.emplace(record.caviar.params, record.caviar.last_quantile);
            record.status[model::Caviar] = record.caviar.converged ? "fitted" : "not_converged";
        } catch (const std::exception&) {
            if (!caviar)
                throw;
            record.caviar = result.calibrations.back().caviar;
            record.caviar.last_quantile = caviar->quantile();
            record.status[model::Caviar] = "previous_fit";
        }
        record.elapsed_ms[model::Caviar] = elapsed(start) / 1e6;
    }

    void fit_baselines(Calibration& record, std::vector<std::int64_t>::const_iterator begin,
                       std::vector<std::int64_t>::const_iterator stop) {
        std::vector<double> history;
        history.reserve(static_cast<std::size_t>(stop - begin));
        for (auto it = begin; it != stop; ++it) {
            const auto j = static_cast<std::size_t>(it - in.return_times.begin());
            history.push_back(sign * in.returns[j] / factor_at(j));
        }
        fit_ewma(history, baselines, record);
        fit_garch(history, baselines, record);
        return_cursor = static_cast<std::size_t>(stop - in.return_times.begin());
    }

    void fit_ewma(const std::vector<double>& history, BaselineState& state, Calibration& b) const {
        auto start = Clock::now();
        const auto seed = ewma_seed(history);
        const auto observed =
            std::count_if(history.begin(), history.end(), [](double r) { return std::isfinite(r); });
        bool decay_converged = true;
        if (observed < 100) {
            if (result.calibrations.empty())
                throw std::invalid_argument(
                    "baseline needs at least 100 observed training returns; use --caviar-only for short histories");
            b.status[model::EwmaNormal] = "previous_fit";
        } else {
            state.lambda = cfg.ewma_lambda;
            if (cfg.estimate_lambda && seed) {
                const auto decay = ewma::estimate_lambda(history, seed->burn, seed->variance,
                                                         cfg.ewma_max_iterations);
                state.lambda = decay.value;
                decay_converged = decay.converged;
            }
            state.variance = ewma::initial_variance(history);
            for (double r : history)
                state.variance = ewma::update_variance(state.variance, r, state.lambda);
            b.status[model::EwmaNormal] = decay_converged ? "fitted" : "not_converged";
        }
        b.ewma_variance = state.variance;
        b.ewma_lambda = state.lambda;
        b.elapsed_ms[model::EwmaNormal] = elapsed(start) / 1e6;

        // EWMA-t shares the EWMA-N variance. Fit only the tail shape
        // from the standardized residuals.
        start = Clock::now();
        const auto residuals = ewma_residuals(history, state.lambda, seed);
        if (residuals.size() < 100) {
            if (result.calibrations.empty())
                throw std::invalid_argument("EWMA-t needs at least 100 standardized training residuals");
            b.status[model::EwmaT] = "previous_fit";
        } else {
            const auto tail = math::fit_unit_t_nu(residuals, 2.5, 60, cfg.ewma_max_iterations);
            state.ewma_nu = tail.value;
            b.status[model::EwmaT] = decay_converged && tail.converged ? "fitted" : "not_converged";
        }
        state.ewma_t_tail = math::std_t_ppf(tau, state.ewma_nu);
        b.ewma_nu = state.ewma_nu;
        b.elapsed_ms[model::EwmaT] = b.elapsed_ms[model::EwmaNormal] + elapsed(start) / 1e6;
    }

    void fit_garch(const std::vector<double>& history, BaselineState& state, Calibration& b) const {
        // A failed refit can reuse the live GARCH state only after
        // the first successful calibration.
        auto start = Clock::now();
        const auto fitted = garch::fit_garch(history);
        if (!fitted.usable()) {
            if (result.calibrations.empty())
                throw std::runtime_error("initial GARCH fit failed: " + fitted.message +
                                         "; use --caviar-only for short histories");
            b.status[model::GarchT] = "previous_fit";
        } else {
            state.garch.reset(fitted.params, fitted.next_variance);
            state.student_tail = math::std_t_ppf(tau, fitted.params.nu);
            b.status[model::GarchT] = garch::to_string(fitted.status);
        }
        const auto& p = state.garch.params();
        b.garch_params = {p.mu, p.omega, p.alpha, p.beta, p.nu};
        b.elapsed_ms[model::GarchT] = elapsed(start) / 1e6;
    }

    // A held price may be confirmed later. Apply its update at confirmation
    // without issuing a forecast retroactively.
    void apply_confirmations(std::int64_t through) {
        while (next_catch_up < catch_up.size() && catch_up[next_catch_up]->confirmed_at <= through) {
            const auto& delayed = *catch_up[next_catch_up++];
            if (delayed.confirmed_at <= result.calibrations.back().training_end)
                continue;
            const auto row = features(delayed);
            caviar->update(row.aggregate_return, row.realized_variance);
            caviar_updates.push_back(&delayed);
        }
    }

    // Same-day delivery means the opening calibration and the prior session
    // are final. Replaying at most one session handles overlapping delays and
    // revisions to previously merged four-bar returns without refitting.
    Forecast as_of(const ArrivalView& view, const caviar::Filter& initial,
                   const BaselineState& baseline) const {
        ReplayInput prefix;
        prefix.returns = view.returns;
        prefix.return_confirmations = view.confirmations;
        for (std::size_t j = 0; j < view.returns.size(); ++j) {
            prefix.return_times.push_back(view.windows[j].target_time);
            prefix.return_slots.push_back(view.windows[j].target_slot);
        }
        Replay branch(prefix, cfg);
        branch.profile = profile;
        branch.caviar = initial;
        branch.baselines = baseline;
        branch.result.calibrations.emplace_back().training_end = result.calibrations.back().training_end;
        for (const auto& w : view.windows) {
            if (w.confirmed_at > 0 && std::isfinite(w.observation.aggregate_return))
                branch.catch_up.push_back(&w);
            branch.apply_confirmations(w.forecast_time);
            branch.process_window(w, &w == &view.windows.back());
        }
        return branch.result.forecasts.back();
    }

    void process_window(const Window& w, bool publish = true) {
        if (!w.emit && w.target_slot < 0) {  // session-only reference replay
            const auto row = features(w);
            caviar->update(row.aggregate_return, row.realized_variance);
            return;
        }

        Forecast f;
        f.forecast_time = w.forecast_time;
        f.target_time = w.target_time;
        f.target_slot = w.target_slot;
        const auto row = features(w);
        f.aggregate_return = row.aggregate_return;
        f.realized_variance = row.realized_variance;
        const double scale = target_factor(w.forecast_time, w.target_slot);
        f.target_return = w.scored_return.value_or(w.observation.target_return);
        f.held_price = w.held_price;
        f.caviar_issued = w.emit && std::isfinite(f.aggregate_return);
        if (f.caviar_issued) {
            f.quantile[model::Caviar] = scale * caviar->update(f.aggregate_return, f.realized_variance);
            f.var[model::Caviar] = position_var(cfg.exposure, f.quantile[model::Caviar]);
            caviar_updates.push_back(&w);
        } else {
            f.aggregate_return = f.realized_variance = f.quantile[model::Caviar] = f.var[model::Caviar] =
                std::nan("");
        }
        if (cfg.compare) {
            consumed.push_back(advance_baselines(w.forecast_time));
            f.quantile[model::EwmaNormal] = baselines.ewma_quantile(normal_tail, scale);
            f.quantile[model::GarchT] = baselines.garch_quantile(scale);
            f.quantile[model::EwmaT] = baselines.ewma_quantile(baselines.ewma_t_tail, scale);
            for (std::size_t m = model::EwmaNormal; m < model::Count; ++m)
                f.var[m] = position_var(cfg.exposure, f.quantile[m]);
        }
        f.evaluated = f.caviar_issued && std::isfinite(f.target_return);
        if (publish)
            result.forecasts.push_back(f);
    }

    // Time model updates on copies of the final states. Preparing the inputs
    // outside the timed batches excludes data lookup and file I/O.
    std::vector<BenchStats> benchmark() const {
        std::vector<BenchStats> bench(cfg.compare ? static_cast<std::size_t>(model::Count) : 1);
        const std::size_t ops = result.forecasts.size();
        auto measure_caviar = [&] {
            struct Input { double aggregate, rv, scale; };
            std::vector<Input> prepared;
            prepared.reserve(caviar_updates.size());
            for (const auto* w : caviar_updates) {
                const auto row = features(*w);
                prepared.push_back({row.aggregate_return, row.realized_variance,
                                    target_factor(w->forecast_time, w->target_slot)});
            }
            caviar::Filter filter = *caviar;
            return time_batches(caviar_updates.size(), cfg.benchmark_batch,
                                cfg.benchmark_min_updates, [&](std::size_t i) {
                const auto& row = prepared[i];
                return position_var(cfg.exposure,
                                    row.scale * filter.update(row.aggregate, row.rv));
            });
        };
        if (!cfg.compare) {
            bench[model::Caviar] = measure_caviar();
            return bench;
        }

        struct Return {
            std::int64_t confirmed;
            double value, divisor;
        };

        std::vector<Return> returns;
        returns.reserve(in.returns.size());
        for (std::size_t j = 0; j < in.returns.size(); ++j)
            returns.push_back({confirmation_at(j), sign * in.returns[j], factor_at(j)});

        struct Step {
            std::size_t begin, end;
            std::int64_t time;
            double scale;
        };

        std::vector<Step> steps;
        steps.reserve(ops);
        for (std::size_t i = 0; i < ops; ++i) {
            const auto& f = result.forecasts[i];
            steps.push_back({consumed[i].first, consumed[i].second, f.forecast_time,
                             target_factor(f.forecast_time, f.target_slot)});
        }

        // Each model starts from its own copy and consumes the same return ranges.
        auto measure = [&](auto update, auto quantile) {
            auto state = baselines;
            return time_batches(ops, cfg.benchmark_batch, cfg.benchmark_min_updates, [&](std::size_t i) {
                const auto& step = steps[i];
                for (auto j = step.begin; j < step.end; ++j) {
                    const auto& r = returns[j];
                    update(state, r.confirmed > step.time ? std::nan("") : r.value / r.divisor);
                }
                return position_var(cfg.exposure, quantile(state, step.scale));
            });
        };
        auto update_ewma = [](BaselineState& state, double r) {
            state.variance = ewma::update_variance(state.variance, r, state.lambda);
        };
        for (const auto m : cfg.benchmark_order) {
            switch (m) {
            case model::Caviar:
                bench[m] = measure_caviar();
                break;
            case model::EwmaNormal:
                bench[m] = measure(update_ewma, [&](const BaselineState& state, double scale) {
                    return state.ewma_quantile(normal_tail, scale);
                });
                break;
            case model::GarchT:
                bench[m] = measure(
                    [](BaselineState& state, double r) { state.garch.update(r); },
                    [](const BaselineState& state, double scale) { return state.garch_quantile(scale); });
                break;
            case model::EwmaT:
                bench[m] = measure(update_ewma, [](const BaselineState& state, double scale) {
                    return state.ewma_quantile(state.ewma_t_tail, scale);
                });
                break;
            }
        }
        return bench;
    }

    void evaluate(const std::vector<BenchStats>& bench) {
        // Score all models on the same targets. Gaps break the sequence of hit transitions.
        for (std::size_t m = 0; m < bench.size(); ++m) {
            ModelSummary summary;
            summary.model = model_name(cfg, result.diurnal, m);
            std::vector<int> hits;
            std::vector<bool> adjacent;
            std::map<int, std::vector<int>> hour_hits;
            std::int64_t previous_target = -1;
            for (const auto& f : result.forecasts) {
                if (!f.evaluated)
                    continue;
                const int hit = sign * f.target_return < f.quantile[m];
                hits.push_back(hit);
                hour_hits[static_cast<int>(((f.forecast_time % 86400) + 86400) % 86400 / 3600)]
                    .push_back(hit);
                adjacent.push_back(f.forecast_time == previous_target);
                previous_target = f.target_time;
                summary.mean_pinball += caviar::pinball(sign * f.target_return, f.quantile[m], tau);
            }
            if (hits.empty())
                throw std::invalid_argument("no observed out-of-sample targets");
            summary.coverage = coverage_with_boundaries(hits, adjacent, tau);
            for (const auto& [hour, group] : hour_hits)
                summary.by_hour.push_back({hour, coverage_test(group, tau)});
            summary.mean_pinball /= static_cast<double>(hits.size());
            summary.mean_ns = bench[m].mean;
            summary.p50_ns = bench[m].p50;
            summary.p95_ns = bench[m].p95;
            summary.p99_ns = bench[m].p99;
            summary.benchmark_updates = bench[m].updates;
            summary.updates_per_second =
                summary.mean_ns > 0 ? 1e9 / summary.mean_ns : std::numeric_limits<double>::infinity();
            // Persistent parameters and filter state, including the intraday profile.
            const std::size_t profile_bytes = profile.size() * sizeof(double);
            summary.state_bytes = m == model::Caviar       ? sizeof(caviar::Filter) + profile_bytes
                                  : m == model::EwmaNormal ? 2 * sizeof(double) + profile_bytes
                                  : m == model::EwmaT
                                      ? 3 * sizeof(double) + profile_bytes
                                      : sizeof(garch::GarchFilter) + sizeof(double) + profile_bytes;
            result.summaries.push_back(summary);
        }
    }
};
}  // namespace

ReplayResult run_replay(const ReplayInput& in, const ReplayConfig& cfg) {
    validate(in, cfg);
    return Replay(in, cfg).run();
}
}  // namespace risk
