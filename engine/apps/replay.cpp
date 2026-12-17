#include "risk/replay.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
double number(const std::string& value) {
    std::size_t used = 0;
    const double result = std::stod(value, &used);
    if (used != value.size() || !std::isfinite(result))
        throw std::invalid_argument("invalid numeric argument");
    return result;
}

int positive_integer(const std::string& value) {
    std::size_t used = 0;
    const int result = std::stoi(value, &used);
    if (used != value.size() || result <= 0)
        throw std::invalid_argument("expected positive integer");
    return result;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        std::string prices, dataset, ticker, output = "results/synthetic", refit, diurnal;
        int window_days = 0;
        bool caviar_only = false, jump_filter = true, session_only = false;
        risk::ReplayConfig cfg;

        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help") {
                std::cout
                    << "realized_caviar --data folder --ticker SYMBOL [--prices alternate_prices_15m.csv]\n"
                    << "  --out folder             output folder\n"
                    << "  --window-days N          initial/rolling training sessions (shared mode; default 40)\n"
                    << "  --refit once|daily       default: daily\n"
                    << "  --exposure E             signed monetary exposure (default 100000)\n"
                    << "  --confidence C           VaR confidence in (.5,1), default .99\n"
                    << "  --lambda L               fixed EWMA lambda in (0,1); default: estimated at each calibration\n"
                    << "  --diurnal on|off         shared mode: baselines on r / U-profile factor (default on)\n"
                    << "                           EWMA is named EWMA-N (ref) with --diurnal off --lambda .94 (RiskMetrics)\n"
                    << "  --caviar-only            disable matched EWMA/GARCH comparison\n"
                    << "  --no-jump-filter         shared mode: let every isolated price jump into the models\n"
                    << "  --session-only           reference replay with same-session features and matched issuance\n"
                    << "  --benchmark-order 0123   update timing order (0 CAViaR, 1 EWMA-N, 2 GARCH-t, 3 EWMA-t)\n"
                    << "  --prices FILE            alternate 15-minute price CSV\n";
                return 0;
            }
            if (arg == "--caviar-only") {
                caviar_only = true;
                continue;
            }
            if (arg == "--session-only") {
                session_only = true;
                continue;
            }
            if (arg == "--no-jump-filter") {
                jump_filter = false;
                continue;
            }
            if (arg != "--prices" && arg != "--data" && arg != "--ticker" && arg != "--window-days" &&
                arg != "--out" && arg != "--refit" && arg != "--exposure" && arg != "--confidence" &&
                arg != "--lambda" && arg != "--diurnal" && arg != "--benchmark-order")
                throw std::invalid_argument("unknown option: " + arg);
            if (i + 1 >= argc)
                throw std::invalid_argument("incomplete option: " + arg);
            const std::string value = argv[++i];
            if (arg == "--benchmark-order") {
                auto sorted = value;
                std::sort(sorted.begin(), sorted.end());
                if (sorted != "0123")
                    throw std::invalid_argument("--benchmark-order requires a permutation of 0123");
                for (std::size_t j = 0; j < value.size(); ++j)
                    cfg.benchmark_order[j] = static_cast<std::size_t>(value[j] - '0');
            } else if (arg == "--prices")
                prices = value;
            else if (arg == "--data")
                dataset = value;
            else if (arg == "--ticker")
                ticker = value;
            else if (arg == "--out")
                output = value;
            else if (arg == "--window-days")
                window_days = positive_integer(value);
            else if (arg == "--refit")
                refit = value;
            else if (arg == "--exposure")
                cfg.exposure = number(value);
            else if (arg == "--confidence")
                cfg.confidence = number(value);
            else if (arg == "--diurnal")
                diurnal = value;
            else {
                cfg.ewma_lambda = number(value);
                cfg.estimate_lambda = false;
            }
        }

        if (dataset.empty() || ticker.empty())
            throw std::invalid_argument("--data and --ticker are required");
        if (!refit.empty() && refit != "daily" && refit != "once")
            throw std::invalid_argument("--refit must be once or daily");
        if (!diurnal.empty() && diurnal != "on" && diurnal != "off")
            throw std::invalid_argument("--diurnal must be on or off");

        cfg.diurnal = diurnal != "off";
        cfg.refit = refit == "once" ? risk::RefitSchedule::Once : risk::RefitSchedule::Daily;
        cfg.compare = !caviar_only;

        auto input =
            risk::load_replay_input(dataset, ticker, window_days, prices, jump_filter, session_only);
        input.description += "\nDataset: " + dataset + "; ticker: " + ticker;
        const auto result = risk::run_replay(input, cfg);
        risk::write_results(input, cfg, result, output);

        if (jump_filter) {
            std::ofstream ev(std::filesystem::path(output) / "jump_events.csv");
            ev << "time,ticker,action,return,z\n" << std::fixed;
            for (const auto& e : input.jump_events)
                ev << e.time << ',' << e.ticker << ',' << e.action << ',' << std::setprecision(6)
                   << e.ret << ',' << std::setprecision(2) << e.z << '\n';
        }

        std::cout << "Wrote " << output << ": " << result.summaries.size() << " models, "
                  << result.forecasts.size() << " forecast times, " << result.calibrations.size()
                  << " calibrations\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
