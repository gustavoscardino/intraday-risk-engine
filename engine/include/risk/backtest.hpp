// VaR exception counts, coverage tests and confidence intervals.
#pragma once

#include <vector>

namespace risk {

enum class TrafficLight { Green, Yellow, Red };
const char* to_string(TrafficLight z);

struct CoverageTest {
    int n = 0;           // observations
    int exceptions = 0;  // loss > VaR
    double expected_rate = 0.0;
    double rate = 0.0;
    double rate_lo = 0.0, rate_hi = 0.0;  // 95% Wilson interval for the exception rate
    double lr_uc = 0.0, p_uc = 1.0;       // Kupiec POF, chi2(1)
    double lr_ind = 0.0, p_ind = 1.0;     // Christoffersen independence, chi2(1)
    double lr_cc = 0.0, p_cc = 1.0;       // conditional coverage, chi2(2)
    double binom_cdf = 0.0;               // P(X <= exceptions) under the model, X ~ Bin(n, p)
    TrafficLight zone = TrafficLight::Green;
};

// hits[t] = 1 if the loss at t exceeded VaR, 0 otherwise. tail_prob = 1 - confidence.
CoverageTest coverage_test(const std::vector<int>& hits, double tail_prob);

// Exclude transitions across missing targets or overnight gaps.
CoverageTest coverage_with_boundaries(const std::vector<int>& hits, const std::vector<bool>& adjacent,
                                      double tail_prob);

// P(X <= k) for X ~ Binomial(n, p).
double binomial_cdf(int k, int n, double p);

// Wilson score interval for a binomial proportion k / n at the given two-sided level.
void wilson_interval(int k, int n, double level, double& lo, double& hi);

}  // namespace risk
