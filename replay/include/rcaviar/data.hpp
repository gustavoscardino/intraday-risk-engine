#pragma once
#include "rcaviar/model.hpp"
#include <cstdint>
#include <optional>
namespace rcaviar {
// observation: what the models see (features, and the target they are fitted on). scored_return:
// the target as printed, when it differs (shared data with the jump filter); the forecasts are
// scored on it, as the other engines score on the prices as printed. emit=false: a catch-up window
// (the bar of a held print that the next bar confirmed): the recursion takes its update, at the
// next bar, before that bar's own, and no forecast is issued at it.
struct Window {
    std::int64_t forecast_time, target_time;
    Observation observation;
    std::optional<double> scored_return{};
    bool emit=true;
    int target_slot=-1;  // -1 for the session-only reference schedule
    std::int64_t confirmed_at=0;
    bool held_price=false;
};
}
