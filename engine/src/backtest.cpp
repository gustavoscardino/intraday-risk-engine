#include "risk/backtest.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "risk/distributions.hpp"

namespace risk {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// x * log(y) with the convention 0 * log(0) = 0.
double xlogy(double x, double y) {
    return x == 0.0 ? 0.0 : x * std::log(y);
}

}  // namespace

const char* to_string(TrafficLight z) {
    switch (z) {
    case TrafficLight::Green:
        return "green";
    case TrafficLight::Yellow:
        return "yellow";
    case TrafficLight::Red:
        return "red";
    }
    return "unknown";
}

double binomial_cdf(int k, int n, double p) {
    if (k < 0)
        return 0.0;
    if (k >= n)
        return 1.0;
    // P(X <= k) = I_{1-p}(n - k, k + 1)
    return math::inc_beta(n - k, k + 1.0, 1.0 - p);
}

void wilson_interval(int k, int n, double level, double& lo, double& hi) {
    if (n <= 0) {
        lo = hi = kNaN;
        return;
    }
    const double z = math::norm_ppf(0.5 + 0.5 * level);
    const double nn = n, ph = k / nn, z2 = z * z;
    const double denom = 1.0 + z2 / nn;
    const double center = (ph + z2 / (2.0 * nn)) / denom;
    const double half = z * std::sqrt(ph * (1.0 - ph) / nn + z2 / (4.0 * nn * nn)) / denom;
    lo = std::max(0.0, center - half);
    hi = std::min(1.0, center + half);
}

static CoverageTest coverage(const std::vector<int>& hits, double p, const std::vector<bool>* adjacent) {
    if (adjacent && (hits.size() != adjacent->size() || !std::isfinite(p) || p <= 0 || p >= 1))
        throw std::invalid_argument("invalid coverage inputs");
    CoverageTest r;
    r.expected_rate = p;
    r.n = static_cast<int>(hits.size());
    if (r.n == 0) {
        if (adjacent)
            r.lr_ind = r.p_ind = r.lr_cc = r.p_cc = kNaN;
        return r;
    }
    for (int h : hits)
        r.exceptions += (h != 0);
    const double n = r.n, x = r.exceptions;
    r.rate = x / n;
    wilson_interval(r.exceptions, r.n, 0.95, r.rate_lo, r.rate_hi);

    // Kupiec proportion-of-failures test.
    r.lr_uc =
        -2.0 * (xlogy(n - x, 1.0 - p) + xlogy(x, p) - xlogy(n - x, 1.0 - r.rate) - xlogy(x, r.rate));
    r.lr_uc = std::fmax(r.lr_uc, 0.0);
    r.p_uc = math::chi2_sf(r.lr_uc, 1.0);

    // Christoffersen independence test (first-order Markov alternative).
    double n00 = 0, n01 = 0, n10 = 0, n11 = 0;
    for (size_t t = 1; t < hits.size(); ++t) {
        if (adjacent && !(*adjacent)[t])
            continue;
        const int a = hits[t - 1] != 0, b = hits[t] != 0;
        if (!a && !b)
            ++n00;
        else if (!a && b)
            ++n01;
        else if (a && !b)
            ++n10;
        else
            ++n11;
    }
    const double pi01 = (n00 + n01) > 0 ? n01 / (n00 + n01) : 0.0;
    const double pi11 = (n10 + n11) > 0 ? n11 / (n10 + n11) : 0.0;
    const double pi = (n01 + n11) / std::fmax(1.0, n00 + n01 + n10 + n11);
    const double l0 = xlogy(n00 + n10, 1.0 - pi) + xlogy(n01 + n11, pi);
    const double l1 =
        xlogy(n00, 1.0 - pi01) + xlogy(n01, pi01) + xlogy(n10, 1.0 - pi11) + xlogy(n11, pi11);
    r.lr_ind = std::fmax(-2.0 * (l0 - l1), 0.0);
    r.p_ind = math::chi2_sf(r.lr_ind, 1.0);
    r.lr_cc = r.lr_uc + r.lr_ind;
    r.p_cc = math::chi2_sf(r.lr_cc, 2.0);

    // With session boundaries there may be no observable transition at all.
    if (adjacent && n00 + n01 + n10 + n11 == 0)
        r.lr_ind = r.p_ind = r.lr_cc = r.p_cc = kNaN;

    // Traffic light: Basel thresholds on the cumulative binomial probability.
    r.binom_cdf = binomial_cdf(r.exceptions, r.n, p);
    if (r.binom_cdf < 0.95)
        r.zone = TrafficLight::Green;
    else if (r.binom_cdf < 0.9999)
        r.zone = TrafficLight::Yellow;
    else
        r.zone = TrafficLight::Red;
    return r;
}

CoverageTest coverage_test(const std::vector<int>& hits, double p) {
    return coverage(hits, p, nullptr);
}

CoverageTest coverage_with_boundaries(const std::vector<int>& hits, const std::vector<bool>& adjacent,
                                      double p) {
    return coverage(hits, p, &adjacent);
}
}  // namespace risk
