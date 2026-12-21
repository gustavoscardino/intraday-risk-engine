#pragma once

#include "risk/caviar.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <map>

#include <string>
#include <vector>
#include "risk/market_data.hpp"
#include "risk/jump_filter.hpp"

namespace risk {
inline constexpr int bar_seconds = 15 * 60;

// The model fits the filtered observation. When scored_return is present,
// the backtest uses that printed return instead. A delayed confirmation can
// advance the filter without issuing a forecast for the past (emit = false).
struct Window {
    std::int64_t forecast_time, target_time;
    caviar::Observation observation;
    std::optional<double> scored_return{};
    bool emit = true;
    int target_slot = -1;  // -1 for the session-only reference schedule
    std::int64_t confirmed_at = 0;
    bool held_price = false;

    // Keep the original intervals so each daily fit can apply its own slot factors.
    struct Segment {
        double value;
        int first_slot, last_slot;
    };
    std::array<Segment, 4> segments{};
    std::size_t segment_count = 0;
};

// Four consecutive intraday returns form the information window; the next
// bar is the target. Missing features and overnight windows are excluded.
// A missing target is NaN; its features still produce a forecast.
// `panel` is the models' view of the prices. With `printed` (the prices as received, same rows),
// each window also carries the target as printed (scored_return); `returns` replaces the bar
// returns of `panel` when the caller already computed them.
std::vector<Window> make_bar_windows(const BarPanel& panel, std::size_t asset,
                                     const BarPanel* printed = nullptr,
                                     const std::vector<double>* returns = nullptr);

// A session prefix screened with only the rows received by one forecast deadline.
struct ArrivalView {
    std::vector<Window> windows;
    std::vector<double> returns;
    std::vector<std::int64_t> confirmations;
};

struct ReplayInput {
    std::map<std::int64_t, ArrivalView> arrival_views;
    std::vector<Window> windows;
    std::int64_t cutoff = 0;
    std::string description;
    std::size_t sessions = 0, training_sessions = 1, bad_rows = 0, duplicates = 0;

    // Every observed grid bar, including warmup and missing observations (NaN).
    std::vector<std::int64_t> return_times, session_starts;
    std::vector<double> returns;
    std::vector<int> return_slots;  // session slot of each return (0 = first bar)
    int bars_per_day = 0;
    std::string protection;                          // data protection applied, for the report
    std::vector<std::int64_t> return_confirmations;  // zero unless a held bar was later confirmed
    std::vector<JumpEvent> jump_events;              // decisions of the jump filter (every stock)
};

// The causal jump filter (risk/jump_filter.hpp) checks every stock in the file
// to detect market-wide moves. Models use filtered prices, while forecasts are scored
// against printed prices.
ReplayInput load_replay_input(const std::string& folder, const std::string& ticker, int window_days = 0,
                              const std::string& prices_path = {}, bool jump_filter = true,
                              bool session_only = false);

}  // namespace risk
