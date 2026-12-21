#pragma once

#include "risk/optimize.hpp"

#include <cstddef>
#include <vector>

namespace risk::ewma {
// The two EWMA models share one variance. Missing bars leave it unchanged.
double update_variance(double variance, double observation, double lambda);
double initial_variance(const std::vector<double>& returns);

// Minimize Gaussian predictive loss on observations following the burn-in period.
math::BrentResult estimate_lambda(const std::vector<double>& returns, std::size_t burn, double seed,
                                  int max_iterations);

// One intraday volatility multiplier per slot. Sparse slots use 1.
std::vector<double> diurnal_profile(int bars_per_day, const std::vector<double>& returns,
                                    const std::vector<int>& slots);
}  // namespace risk::ewma
