#pragma once

#include "risk/input.hpp"
#include "risk/backtest.hpp"

#include <array>
#include <string>

namespace risk {
enum class RefitSchedule { Once, Daily };

namespace model {
enum Index : std::size_t { Caviar, EwmaNormal, GarchT, EwmaT, Count };
}

struct ReplayConfig {
    RefitSchedule refit = RefitSchedule::Once;
    bool compare = false;
    double exposure = 100000, confidence = .99, ewma_lambda = .94;
    // Re-estimate lambda and the intraday volatility profile at each calibration.
    bool estimate_lambda = true, diurnal = true;
    int ewma_max_iterations = 200;

    // Model-stage latency is timed over batches of this many updates (clock resolution).
    std::size_t benchmark_batch = 1000, benchmark_min_updates = 2000000;
    caviar::FitOptions fit_options;
    std::array<std::size_t, model::Count> benchmark_order{
        model::Caviar, model::EwmaNormal, model::GarchT, model::EwmaT};
};

struct Forecast {
    std::int64_t forecast_time = 0, target_time = 0;
    double aggregate_return = 0, realized_variance = 0, target_return = 0;

    // Quantiles are on signed returns: r for longs, -r for shorts.
    // Models: 0 Realized-CAViaR, 1 EWMA-N, 2 GARCH-t, 3 EWMA-t (same EWMA sigma as 1, t tail).
    std::array<double, model::Count> quantile{}, var{};
    bool evaluated = false;  // an observed outcome shared by every requested model
    bool caviar_issued = true;
    bool held_price = false;
    int target_slot = -1;
};

struct Calibration {
    std::int64_t effective_time = 0, training_start = 0, training_end = 0;
    caviar::FitResult caviar;
    double ewma_variance = 0, ewma_lambda = 0, ewma_nu = 0;
    std::array<double, 5> garch_params{};  // mu, omega, alpha, beta, nu
    std::array<double, model::Count> elapsed_ms{};
    std::array<std::string, model::Count> status;
    std::vector<double> diurnal;
};

struct HourCoverage {
    int hour = 0;  // hour of day in which the target interval starts (exchange clock)
    CoverageTest coverage;
};

struct ModelSummary {
    std::string model;
    CoverageTest coverage;
    std::vector<HourCoverage> by_hour;

    // Latency per model update (+ quantile + monetary VaR), from batch timings:
    // mean = total time / updates; percentiles over the per-update mean of each batch.
    double mean_pinball = 0, mean_ns = 0, p50_ns = 0, p95_ns = 0, p99_ns = 0, updates_per_second = 0;
    std::size_t state_bytes = 0, benchmark_updates = 0;
};

struct ReplayResult {
    bool diurnal = false;  // all models deseasonalized
    std::vector<Forecast> forecasts;
    std::vector<Calibration> calibrations;
    std::vector<ModelSummary> summaries;
};

// A common set of target timestamps and one calibration calendar for all models.
ReplayResult run_replay(const ReplayInput& input, const ReplayConfig& config = {});
void write_results(const ReplayInput& input, const ReplayConfig& config, const ReplayResult& result,
                   const std::string& folder);

// Quantile belongs to sign(exposure)*return. Short loss is -exposure*expm1(r).
double position_var(double exposure, double signed_quantile);
}  // namespace risk
