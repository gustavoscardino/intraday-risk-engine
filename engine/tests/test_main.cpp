#include "risk/ewma.hpp"
#include "risk/distributions.hpp"
#include "risk/input.hpp"
#include "risk/replay.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace {
int checks = 0;

void require(bool condition, const char* message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}

void close(double actual, double expected, double tolerance = 1e-12) {
    require(std::abs(actual - expected) <= tolerance, "numeric mismatch");
}

template <class F> void rejects(F fn) {
    bool rejected = false;
    try {
        fn();
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, "invalid input accepted");
}
}  // namespace

int main() {
    try {
        // Missing returns leave the single-stock EWMA state unchanged.
        const double missing_return = std::numeric_limits<double>::quiet_NaN();
        close(risk::ewma::initial_variance({missing_return, 0.01, -0.03}), 0.0005);
        close(risk::ewma::initial_variance({missing_return, 0.0}), 1e-14, 1e-20);
        close(risk::ewma::update_variance(0.0005, missing_return, 0.94), 0.0005);
        close(risk::ewma::update_variance(0.0005, -0.02, 0.94), 0.000494);
        const auto flat = risk::ewma::diurnal_profile(2, {0.01, missing_return}, {0, 1});
        require(flat == std::vector<double>{1, 1}, "sparse profile must use unit factors");

        // The web calculator uses both tail factors even though replay reports only VaR.
        const auto normal = risk::math::tail_factors(risk::math::Dist::Normal, 0, .99);
        const auto student = risk::math::tail_factors(risk::math::Dist::StudentT, 8, .99);
        close(normal.var, 2.326347874, 1e-9);
        close(normal.es, 2.665214220, 1e-9);
        close(student.var, 2.508407463, 1e-9);
        close(student.es, 3.109802024, 1e-9);

        risk::caviar::Filter filter({-.001, .8, -.2, -.3}, -.01);
        close(filter.update(-.002, 1e-6), -.0097);
        close(risk::caviar::pinball(-.02, -.01, .01), .0099);
        close(risk::caviar::pinball(.02, -.01, .01), .0003);
        close(risk::caviar::long_var(100000, -.01), 100000 * (1 - std::exp(-.01)), 1e-10);
        rejects([&] { filter.update(0, -1); });
        close(filter.quantile(), -.0097);
        rejects([&] { filter.update(std::numeric_limits<double>::quiet_NaN(), 0); });
        rejects([] { risk::caviar::Filter f({0, 1, 0, 0}, -.01); });
        rejects([] { risk::caviar::long_var(-1, -.01); });
        rejects([] { risk::caviar::pinball(0, 0, 1); });

        // Hold out the final observation to check that the fitted filter resumes correctly.
        std::vector<risk::caviar::Observation> generated;
        for (int i = 0; i <= 400; ++i) {
            generated.push_back({.01 * std::sin(.23 * i), 1e-4 * (2 + std::cos(.11 * i)),
                                 .008 * std::sin(.37 * i) - .003 * std::cos(.51 * i)});
        }
        std::vector<risk::caviar::Observation> training;
        for (std::size_t i = 0; i < 400; ++i)
            training.push_back(generated[i]);
        const auto fitted = risk::caviar::fit(training);
        require(fitted.params.valid(), "fit parameters invalid");
        require(fitted.mean_loss <= fitted.constant_loss + 1e-15, "fit worse than constant candidate");
        risk::caviar::Filter replay(fitted.params, fitted.initial_quantile);
        double loss = 0;
        for (const auto& row : training)
            loss += risk::caviar::pinball(
                row.target_return, replay.update(row.aggregate_return, row.realized_variance), .01);
        close(loss / static_cast<double>(training.size()), fitted.mean_loss);
        close(replay.quantile(), fitted.last_quantile);
        risk::caviar::Filter resumed(fitted.params, fitted.last_quantile);
        close(resumed.update(generated[400].aggregate_return, generated[400].realized_variance),
              replay.update(generated[400].aggregate_return, generated[400].realized_variance));
        auto scaled = training;
        for (auto& row : scaled) {
            row.aggregate_return *= 100;
            row.target_return *= 100;
            row.realized_variance *= 10000;
        }
        const auto scaled_fit = risk::caviar::fit(scaled);
        close(scaled_fit.mean_loss, 100 * fitted.mean_loss, 1e-10);
        rejects([] { risk::caviar::fit({}); });
        training[0].target_return = std::numeric_limits<double>::infinity();
        rejects([&] { risk::caviar::fit(training); });
        const auto coverage = risk::coverage_test({0, 0, 1, 0, 0}, .01);
        require(coverage.exceptions == 1 && coverage.n == 5, "coverage counts");
        require(std::isfinite(coverage.p_uc) && std::isfinite(coverage.p_ind) &&
                    std::isfinite(coverage.p_cc),
                "coverage p-values");
        std::vector<risk::BarRow> bars;
        for (int day = 0; day < 2; ++day)
            for (int bar = 0; bar < 8; ++bar) {
                risk::BarRow row;
                row.time = {20261005 + day, 615 + 15 * bar, 0};
                row.ticker = "TEST";
                row.open = 100 * std::exp(.001 * bar);
                row.close = 100 * std::exp(.001 * (bar + 1));
                bars.push_back(row);
            }
        const auto panel = risk::build_panel(bars, {"TEST"});
        const auto shared = risk::make_bar_windows(panel, 0);
        require(shared.size() == 8, "session-safe window count");
        close(shared[0].observation.aggregate_return, .004);
        close(shared[0].observation.realized_variance, 4e-6);
        close(shared[0].observation.target_return, .001);
        require(shared[0].target_time - shared[0].forecast_time == 900, "shared target horizon");
        require(shared[1].forecast_time == shared[0].target_time, "shared non-overlapping targets");
        require(shared[4].forecast_time - shared[3].target_time > 900, "overnight window included");
        auto future_panel = panel;
        future_panel.close[4] *= 1.1;
        const auto future_windows = risk::make_bar_windows(future_panel, 0);
        close(future_windows[0].observation.aggregate_return, shared[0].observation.aggregate_return);
        close(future_windows[0].observation.realized_variance, shared[0].observation.realized_variance);
        require(future_windows[0].observation.target_return != shared[0].observation.target_return,
                "future target unchanged");
        // One missing price (day 0, slot 3): no forecast at that bar; the three later windows of the
        // day whose hour contains it merge the two returns around it (sum of squares of a coarser
        // partition); every bar return here is .001, so the merged one is .002.
        auto missing_panel = panel;
        missing_panel.close[3] = std::nan("");
        const auto merged = risk::make_bar_windows(missing_panel, 0);
        require(merged.size() == 7, "a window with one missing price must be kept");
        require(merged[0].forecast_time == shared[1].forecast_time, "no forecast at the missing bar");
        close(merged[0].observation.aggregate_return, .004);
        close(merged[0].observation.realized_variance, 2 * 1e-6 + 4e-6, 1e-15);
        auto two_missing = missing_panel;
        two_missing.close[5] = std::nan("");
        // day 0 keeps the windows ending at slot 4 (one missing price) and slot 6 (two missing prices,
        // its start and end known); slots 3 and 5 have no forecast, slot 7 no price at its start
        const auto two = risk::make_bar_windows(two_missing, 0);
        require(two.size() == 2 + 4, "a window with two missing prices must be kept");
        close(two[1].observation.aggregate_return, .004);
        close(two[1].observation.realized_variance, 2 * 4e-6, 1e-15);
        auto three_missing = two_missing;
        three_missing.close[4] = std::nan("");
        require(risk::make_bar_windows(three_missing, 0).size() == 4,
                "a window with three missing prices must be dropped");
        auto missing_target = panel;
        missing_target.close[4] = std::nan("");
        const auto unscored = risk::make_bar_windows(missing_target, 0);
        require(unscored[0].forecast_time == shared[0].forecast_time &&
                    std::isnan(unscored[0].observation.target_return),
                "missing future target suppressed observed features");
        close(unscored[0].observation.realized_variance, shared[0].observation.realized_variance);
        // With the prices as printed beside the models' view, the target the forecast is scored on is
        // the printed one, while the model is fitted on its view (a held print is not a model target).
        auto held_view = panel;
        held_view.close[4] = std::nan("");
        const auto with_printed = risk::make_bar_windows(held_view, 0, &panel);
        require(
            with_printed[0].forecast_time == shared[0].forecast_time &&
                std::isnan(with_printed[0].observation.target_return) && with_printed[0].scored_return &&
                std::abs(*with_printed[0].scored_return - shared[0].observation.target_return) < 1e-15,
            "scored target as printed, model target from the view");
        // The jump filter on the shared data: the bad ticks of the degraded synthetic feed are removed
        // before the features, so the realized variances come back towards those of the clean feed.
        const auto data_dir =
            std::filesystem::path(__FILE__).parent_path() / ".." / ".." / ".." / "data" / "synthetic";
        if (std::filesystem::exists(data_dir / "prices_15m_degraded.csv")) {
            const auto clean = risk::load_replay_input(data_dir.string(), "XPET3", 0, {}, false, true);
            const auto off =
                risk::load_replay_input(data_dir.string(), "XPET3", 0,
                                        (data_dir / "prices_15m_degraded.csv").string(), false, true);
            const auto on =
                risk::load_replay_input(data_dir.string(), "XPET3", 0,
                                        (data_dir / "prices_15m_degraded.csv").string(), true, true);
            auto rv_error = [&](const risk::ReplayInput& d) {
                std::map<std::int64_t, double> ref;
                for (const auto& w : clean.windows)
                    ref[w.forecast_time] = w.observation.realized_variance;
                double err = 0;
                for (const auto& w : d.windows) {
                    const auto it = ref.find(w.forecast_time);
                    if (it != ref.end())
                        err += std::abs(
                            std::log((w.observation.realized_variance + 1e-12) / (it->second + 1e-12)));
                }
                return err;
            };
            std::size_t bad_ticks = 0;
            for (const auto& e : on.jump_events)
                bad_ticks += e.action == "BAD_TICK";
            require(bad_ticks > 0 && off.jump_events.empty(),
                    "the filter decides the degraded feed's jumps");
            require(rv_error(on) < 0.5 * rv_error(off),
                    "the filtered features stay close to the clean feed's");
            // A genuine move confined to one stock (XVAR3, -9% at 2026-08-21 13:15, held one bar and
            // confirmed): the recursion receives exactly the updates of the unprotected model, the held
            // bar's as a catch-up window (no forecast issued at it), so the shock is not damped.
            const auto shock_on = risk::load_replay_input(data_dir.string(), "XVAR3", 0, {}, true, true);
            const auto shock_off =
                risk::load_replay_input(data_dir.string(), "XVAR3", 0, {}, false, true);
            std::map<std::int64_t, const risk::Window*> by_time;
            for (const auto& w : shock_off.windows)
                by_time[w.forecast_time] = &w;
            std::size_t catch_ups = 0, same = 0;
            bool equal_features = shock_on.windows.size() == shock_off.windows.size();
            for (const auto& w : shock_on.windows) {
                catch_ups += !w.emit;
                const auto it = by_time.find(w.forecast_time);
                if (it == by_time.end()) {
                    equal_features = false;
                    continue;
                }
                same += w.observation.aggregate_return == it->second->observation.aggregate_return &&
                        w.observation.realized_variance == it->second->observation.realized_variance;
            }
            require(catch_ups >= 1 && equal_features && same == shock_on.windows.size(),
                    "a confirmed held print feeds the recursion the unprotected model's updates");
        }
        auto partial = scaled;
        partial[10].target_return = std::nan("");
        const auto partial_fit = risk::caviar::fit(partial);
        risk::caviar::Filter partial_filter(partial_fit.params, partial_fit.initial_quantile);
        double partial_loss = 0;
        for (const auto& row : partial) {
            const double q = partial_filter.update(row.aggregate_return, row.realized_variance);
            if (std::isfinite(row.target_return))
                partial_loss += risk::caviar::pinball(row.target_return, q, .01);
        }
        close(partial_loss / static_cast<double>(partial.size() - 1), partial_fit.mean_loss);
        close(partial_filter.quantile(), partial_fit.last_quantile);
        rejects([&] { risk::make_bar_windows(panel, 1); });
        const std::vector<int> hits = {0, 0, 1, 0, 1, 1, 0};
        const auto contiguous =
            risk::coverage_with_boundaries(hits, std::vector<bool>(hits.size(), true), .01);
        const auto original = risk::coverage_test(hits, .01);
        close(contiguous.lr_ind, original.lr_ind);
        close(contiguous.p_cc, original.p_cc);
        const auto segmented =
            risk::coverage_with_boundaries({0, 1, 1, 0}, {false, true, false, true}, .01);
        close(segmented.lr_ind, 4 * std::log(2.0));
        const auto isolated = risk::coverage_with_boundaries({0, 1}, {false, false}, .01);
        require(std::isnan(isolated.p_ind), "undefined independence must be NaN");
        rejects([] { risk::coverage_with_boundaries({0}, {}, .01); });
        close(risk::position_var(-100000, -.01), 100000 * std::expm1(.01));
        close(risk::position_var(100000, -.01), risk::caviar::long_var(100000, -.01));
        close(risk::position_var(0, -.01), 0);
        rejects([] { risk::position_var(1, .01); });
        // End-to-end causal replay, aligned daily calibration, and short direction.
        risk::ReplayInput input;
        input.training_sessions = 5;
        for (int day = 0; day < 8; ++day) {
            const std::int64_t base = day * 86400;
            input.session_starts.push_back(base);
            for (int slot = 0; slot < 28; ++slot) {
                const auto time = base + (slot + 1) * 900;
                const double r =
                    .002 * std::sin(day * 28 + slot) + .001 * std::cos(.37 * (day * 28 + slot));
                input.return_times.push_back(time);
                input.returns.push_back(r);
                if (slot >= 3 && slot < 27) {
                    double aggregate = 0, rv = 0;
                    for (int j = 0; j < 4; ++j) {
                        const double x =
                            input.returns[input.returns.size() - 1 - static_cast<std::size_t>(j)];
                        aggregate += x;
                        rv += x * x;
                    }
                    const double target = .002 * std::sin(day * 28 + slot + 1) +
                                          .001 * std::cos(.37 * (day * 28 + slot + 1));
                    input.windows.push_back({time, time + 900, {aggregate, rv, target}});
                    auto& window = input.windows.back();
                    for (int k = slot - 3; k <= slot; ++k)
                        window.segments[window.segment_count++] = {input.returns[day * 28 + k], k, k};
                }
            }
        }
        input.cutoff = input.return_times[5 * 28 - 1];
        risk::ReplayConfig config;
        config.compare = true;
        config.refit = risk::RefitSchedule::Daily;
        config.fit_options.starts = 2;
        config.fit_options.max_iterations = 120;
        const auto matched = risk::run_replay(input, config);
        require(matched.calibrations.size() == 3, "missing daily refits");
        require(matched.summaries.size() == 4, "missing baseline models");
        require(matched.summaries[3].model == "EWMA-t", "EWMA-t missing");
        for (const auto& c : matched.calibrations)
            require(c.status[risk::model::EwmaNormal] == "fitted" &&
                        c.status[risk::model::EwmaT] == "fitted",
                    "EWMA searches should meet tolerance with the default budget");

        // Force the iteration limit without changing the production tolerances.
        auto limited = config;
        limited.refit = risk::RefitSchedule::Once;
        limited.benchmark_min_updates = 1000;
        limited.ewma_max_iterations = 1;
        const auto stopped = risk::run_replay(input, limited);
        const auto& fit = stopped.calibrations.front();
        require(fit.status[risk::model::EwmaNormal] == "not_converged" &&
                    fit.status[risk::model::EwmaT] == "not_converged",
                "both EWMA fits must flag exhausted searches");
        require(std::isfinite(stopped.forecasts.front().quantile[risk::model::EwmaNormal]) &&
                    std::isfinite(stopped.forecasts.front().quantile[risk::model::EwmaT]),
                "usable EWMA estimates must still produce forecasts");
        limited.estimate_lambda = false;
        const auto fixed = risk::run_replay(input, limited);
        close(fixed.calibrations.front().ewma_lambda, limited.ewma_lambda);
        require(fixed.calibrations.front().status[risk::model::EwmaNormal] == "fitted" &&
                    fixed.calibrations.front().status[risk::model::EwmaT] == "not_converged",
                "a fixed decay must leave only the tail search subject to the limit");
        limited.ewma_max_iterations = 0;
        rejects([&] { risk::run_replay(input, limited); });

        for (const auto& f : matched.forecasts) {  // EWMA-t: same sigma as EWMA-N, heavier 1% tail
            require(f.quantile[3] < f.quantile[1], "EWMA-t 99% quantile must be beyond the Normal one");
            close(f.quantile[3] / f.quantile[1],
                  matched.forecasts.front().quantile[3] / matched.forecasts.front().quantile[1], 1e-9);
            if (&f != &matched.forecasts.front())
                break;
        }
        for (const auto& c : matched.calibrations)
            require(c.ewma_nu >= 2.5 && c.ewma_nu <= 60, "EWMA-t nu out of range");
        for (const auto& s : matched.summaries)
            require(s.coverage.n == 72, "models must use identical target sets");
        for (const auto& c : matched.calibrations)
            require(c.training_end < c.effective_time, "calibration sees forecast future");
        require(matched.calibrations[1].training_start == input.session_starts[1],
                "window must roll by session");
        auto perturbed = input;
        const auto first_time = matched.forecasts.front().forecast_time;
        for (std::size_t j = 0; j < perturbed.returns.size(); ++j)
            if (perturbed.return_times[j] > first_time)
                perturbed.returns[j] *= 2;
        for (auto& w : perturbed.windows)
            if (w.target_time > first_time)
                w.observation.target_return *= 2;
        const auto causal = risk::run_replay(perturbed, config);
        for (std::size_t m = 0; m < 4; ++m)
            close(causal.forecasts.front().quantile[m], matched.forecasts.front().quantile[m]);
        config.refit = risk::RefitSchedule::Once;
        const auto once = risk::run_replay(input, config);
        require(once.calibrations.size() == 1, "once must not refit daily");
        auto sparse = input;
        for (auto& w : sparse.windows)
            if (w.forecast_time >= 5 * 86400 && w.forecast_time < 6 * 86400)
                w.observation.target_return = std::nan("");
        config.refit = risk::RefitSchedule::Daily;
        const auto fallback = risk::run_replay(sparse, config);
        require(fallback.calibrations[1].status[0] == "previous_fit",
                "failed rolling fit must preserve previous model");
        for (const auto& s : fallback.summaries)
            require(s.coverage.n == 48, "missing targets must not change model sample alignment");
        config.refit = risk::RefitSchedule::Once;
        config.exposure = -200000;
        const auto short_run = risk::run_replay(input, config);
        for (const auto& f : short_run.forecasts)
            for (std::size_t m = 0; m < 4; ++m)
                close(f.var[m], 200000 * std::expm1(-f.quantile[m]), 1e-10);
        // Diurnal baselines: with a strong U shape, the same filter state gives a wider VaR for a
        // target at a volatile slot; returns enter the filters divided by their slot factor.
        auto seasonal = input;
        seasonal.bars_per_day = 28;
        for (std::size_t j = 0; j < seasonal.returns.size(); ++j) {
            const int slot = static_cast<int>(j % 28);
            seasonal.return_slots.push_back(slot);
            seasonal.returns[j] *= (slot < 4 || slot > 23) ? 3.0 : 1.0;
        }
        risk::ReplayConfig seasonal_config;
        seasonal_config.compare = true;
        seasonal_config.refit = risk::RefitSchedule::Once;
        seasonal_config.fit_options.starts = 2;
        seasonal_config.fit_options.max_iterations = 120;
        const auto deseasonalized = risk::run_replay(seasonal, seasonal_config);
        require(deseasonalized.diurnal, "diurnal adjustment not applied");
        require(deseasonalized.calibrations.front().diurnal.size() == 28, "profile missing");
        const auto& u = deseasonalized.calibrations.front().diurnal;
        require(u[0] > 2 * u[12] && u[27] > 2 * u[12], "U profile not recovered");
        seasonal_config.diurnal = false;
        const auto raw = risk::run_replay(seasonal, seasonal_config);
        require(!raw.diurnal && raw.calibrations.front().diurnal.empty(), "diurnal flag ignored");
        for (const auto& s : deseasonalized.summaries)
            require(s.benchmark_updates >= 1000 && s.mean_ns > 0, "batch benchmark missing");
        risk::ReplayConfig reference = seasonal_config;
        reference.estimate_lambda = false;
        reference.ewma_lambda = .94;
        require(risk::run_replay(seasonal, reference).summaries[1].model == "EWMA-N (ref)",
                "RiskMetrics name");
        require(deseasonalized.summaries[1].model == "EWMA-N", "estimated EWMA name");
        auto wrong = input;
        wrong.windows.front().target_time = wrong.windows.front().forecast_time + 300;
        rejects([&] { risk::run_replay(wrong, config); });
        wrong = input;
        wrong.windows[1].forecast_time -= 300;
        wrong.windows[1].target_time -= 300;
        rejects([&] { risk::run_replay(wrong, config); });
        config.confidence = 1;
        rejects([&] { risk::run_replay(input, config); });
        std::cout << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
