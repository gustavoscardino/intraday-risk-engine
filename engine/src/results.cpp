#include "risk/replay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <stdexcept>

namespace risk {
void write_results(const ReplayInput& in, const ReplayConfig& cfg, const ReplayResult& result,
                   const std::string& folder) {
    std::filesystem::create_directories(folder);
    auto output = [&](const char* name) {
        std::ofstream file(std::filesystem::path(folder) / name);
        if (!file)
            throw std::runtime_error(std::string("cannot write ") + name);
        file << std::setprecision(17);
        return file;
    };

    auto forecasts = output("forecasts.csv"), risk = output("risk_15m.csv"),
         backtest = output("backtest_summary.csv"), parameters = output("params_daily.csv"),
         benchmark = output("benchmark.csv"), report = output("report.txt"),
         by_hour = output("backtest_by_hour.csv");
    auto availability = output("availability.csv");
    availability << "model,forecast_time,target_time,target_slot,status,outcome_observed\n";
    auto name = [&](std::size_t m) { return result.summaries[m].model; };
    forecasts
        << "model,forecast_time,target_time,aggregate_return,realized_variance,quantile,exposure,var,target_return,realized_pnl,exception,evaluated\n";
    risk << "model,forecast_time,target_time,exposure,confidence,var,realized_pnl,evaluated\n";
    for (const auto& f : result.forecasts)
        for (std::size_t m = 0; m < result.summaries.size(); ++m) {
            const bool observed = std::isfinite(f.target_return);
            const bool issued = m != model::Caviar || f.caviar_issued;
            const char* status = issued ? "issued" : f.held_price ? "held_price" : "missing_features";
            availability << name(m) << ',' << f.forecast_time << ',' << f.target_time << ','
                         << f.target_slot << ',' << status << ',' << observed << '\n';
            if (!issued)
                continue;
            const double pnl = observed ? cfg.exposure * std::expm1(f.target_return) : std::nan("");
            // Output quantile uses the original asset-return direction (upper tail for shorts).
            const double q = cfg.exposure < 0 ? -f.quantile[m] : f.quantile[m];
            forecasts << name(m) << ',' << f.forecast_time << ',' << f.target_time << ','
                      << f.aggregate_return << ',' << f.realized_variance << ',' << q << ','
                      << cfg.exposure << ',' << f.var[m] << ',' << f.target_return << ',' << pnl << ',';
            if (observed)
                forecasts << ((cfg.exposure < 0 ? -f.target_return : f.target_return) < f.quantile[m]);
            forecasts << ',' << f.evaluated << '\n';
            risk << name(m) << ',' << f.forecast_time << ',' << f.target_time << ',' << cfg.exposure
                 << ',' << cfg.confidence << ',' << f.var[m] << ',' << pnl << ',' << f.evaluated << '\n';
        }
    backtest
        << "model,confidence,n,exceptions,rate,expected_rate,kupiec_p,christoffersen_ind_p,conditional_coverage_p,mean_pinball\n";
    benchmark
        << "model,mean_ns,p50_ns,p95_ns,p99_ns,updates_per_second,state_bytes,timed_updates,batch_size\n";
    by_hour << "model,hour,n,exceptions,rate,expected_rate,kupiec_p\n";

    // Report the time range of scored forecasts, including gaps between them.
    std::int64_t first_tod = 86400, last_tod = -1;
    for (const auto& f : result.forecasts)
        if (f.evaluated) {
            const auto tod = ((f.forecast_time % 86400) + 86400) % 86400;
            first_tod = std::min(first_tod, tod);
            last_tod = std::max(last_tod, tod);
        }
    auto clock_text = [](std::int64_t seconds) {
        char text[8];
        std::snprintf(text, sizeof text, "%02d:%02d", static_cast<int>(seconds / 3600),
                      static_cast<int>(seconds % 3600 / 60));
        return std::string(text);
    };
    report
        << "Matched intraday VaR replay\n"
        << in.description << "\nConfidence: " << cfg.confidence << "; signed exposure: " << cfg.exposure
        << "\nRefit: " << (cfg.refit == RefitSchedule::Daily ? "daily rolling" : "once")
        << "; calibrations: " << result.calibrations.size() << "\nInitial training cutoff: " << in.cutoff
        << "; horizon seconds: " << bar_seconds << "\nOOS forecast times: " << result.forecasts.size()
        << "\nReturns/quantiles are log returns. Monetary VaR and P&L use expm1 (no linear P&L approximation).\n"
        << "Evaluation: same observed non-overlapping targets for every model; independence excludes session/gap transitions.\n"
        << "EWMA: lambda "
        << (cfg.estimate_lambda ? "estimated at each calibration (Gaussian predictive QLIKE)"
                                : "fixed at " + std::to_string(cfg.ewma_lambda))
        << "; EWMA-t: the EWMA-N sigma with a unit-variance t tail, nu estimated at each calibration (maximum likelihood on the standardized EWMA residuals)"
        << "; GARCH: zero-mean Student-t; all models "
        << (result.diurnal ? "deseasonalized by the U profile of each training window (r / s_slot)"
                           : "without diurnal adjustment")
        << ".\n"
        << "Evaluated targets start between " << clock_text(first_tod) << " and " << clock_text(last_tod)
        << " (exchange clock). Per-model issuance is in availability.csv.\n"
        << "Baselines: one filter each, on 15m returns"
        << (result.diurnal ? " divided by the U profile" : " (no diurnal adjustment)")
        << ", exact next-bar targets.\n"
        << "Latency: per forecast, model update(s) + return quantile + monetary VaR, timed in batches of "
        << cfg.benchmark_batch
        << " over the out-of-sample sequence (clock overhead spread over the batch); prepared inputs, no CSV/features/scoring/refit.\n"
        << "Baselines consume all intervening observations of their timeline; CAViaR consumes complete feature windows.\n"
        << "State bytes: persistent filter, cached quantiles and slot factors; excludes history, prepared features, allocator overhead and measurements.\n"
        << "Shorts fit the lower tail of -return. Coverage tests are asymptotic; small tail samples have low power.\n";
    for (const auto& s : result.summaries) {
        const auto& c = s.coverage;
        backtest << s.model << ',' << cfg.confidence << ',' << c.n << ',' << c.exceptions << ','
                 << c.rate << ',' << 1 - cfg.confidence << ',' << c.p_uc << ',' << c.p_ind << ','
                 << c.p_cc << ',' << s.mean_pinball << '\n';
        benchmark << s.model << ',' << s.mean_ns << ',' << s.p50_ns << ',' << s.p95_ns << ',' << s.p99_ns
                  << ',' << s.updates_per_second << ',' << s.state_bytes << ',' << s.benchmark_updates
                  << ',' << cfg.benchmark_batch << '\n';
        for (const auto& h : s.by_hour)
            by_hour << s.model << ',' << h.hour << ',' << h.coverage.n << ',' << h.coverage.exceptions
                    << ',' << h.coverage.rate << ',' << 1 - cfg.confidence << ',' << h.coverage.p_uc
                    << '\n';
        report << s.model << ": n=" << c.n << " exceptions=" << c.exceptions << " rate=" << c.rate
               << " Kupiec_p=" << c.p_uc << " independence_p=" << c.p_ind
               << " conditional_coverage_p=" << c.p_cc << " mean_pinball=" << s.mean_pinball
               << "\n  mean_ns=" << s.mean_ns << " p50_ns=" << s.p50_ns << " p95_ns=" << s.p95_ns
               << " p99_ns=" << s.p99_ns << " updates_per_second=" << s.updates_per_second
               << " state_bytes=" << s.state_bytes << '\n';
        report << "  exception rate by hour of the target start:";
        for (const auto& h : s.by_hour)
            report << ' ' << h.hour << "h " << 100 * h.coverage.rate << "% (" << h.coverage.exceptions
                   << '/' << h.coverage.n << ')';
        report << '\n';
    }
    parameters
        << "effective_time,training_start,training_end,model,phase,status,fit_ms,beta0,beta1,beta2,beta3,initial_quantile,last_quantile,mean_pinball,constant_pinball,evaluations,ewma_variance,mu,omega,alpha,beta,nu,lambda\n";

    for (const auto& c : result.calibrations) {
        // Phase is always zero. Preserve its column for existing analysis scripts.
        auto emit = [&](std::size_t index, const std::array<double, 16>& values) {
            parameters << c.effective_time << ',' << c.training_start << ',' << c.training_end << ','
                       << name(index) << ",0," << c.status[index] << ',' << c.elapsed_ms[index];
            for (double value : values) {
                parameters << ',';
                if (std::isfinite(value))
                    parameters << value;
            }
            parameters << '\n';
        };
        const auto& p = c.caviar.params;
        std::array<double, 16> values;
        values.fill(std::nan(""));
        values[0] = p.beta0;
        values[1] = p.beta1;
        values[2] = p.beta2;
        values[3] = p.beta3;
        values[4] = c.caviar.initial_quantile;
        values[5] = c.caviar.last_quantile;
        values[6] = c.caviar.mean_loss;
        values[7] = c.caviar.constant_loss;
        values[8] = c.caviar.evaluations;
        emit(model::Caviar, values);
        if (cfg.compare) {
            values.fill(std::nan(""));
            values[9] = c.ewma_variance;
            values[15] = c.ewma_lambda;
            emit(model::EwmaNormal, values);
            values.fill(std::nan(""));
            std::copy(c.garch_params.begin(), c.garch_params.end(), values.begin() + 10);
            emit(model::GarchT, values);
            values.fill(std::nan(""));
            values[9] = c.ewma_variance;
            values[14] = c.ewma_nu;
            values[15] = c.ewma_lambda;
            emit(model::EwmaT, values);
        }
    }
    if (!result.calibrations.empty() && !result.calibrations.back().diurnal.empty()) {
        auto profile_file = output("diurnal_profile.csv");
        profile_file << "slot,factor\n";
        const auto& profile = result.calibrations.back().diurnal;
        for (std::size_t k = 0; k < profile.size(); ++k)
            profile_file << k << ',' << profile[k] << '\n';
        profile_file.close();
        if (!profile_file)
            throw std::runtime_error("output write failed");
    }
    for (auto* file :
         {&forecasts, &risk, &backtest, &parameters, &benchmark, &report, &by_hour, &availability}) {
        file->close();
        if (!*file)
            throw std::runtime_error("output write failed");
    }
}
}  // namespace risk
