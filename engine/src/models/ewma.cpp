#include "risk/ewma.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace risk::ewma {
double update_variance(double variance, double observation, double lambda) {
    if (!std::isfinite(observation))
        return variance;
    return lambda * variance + (1.0 - lambda) * observation * observation;
}

double initial_variance(const std::vector<double>& returns) {
    double squares = 0.0;
    std::size_t count = 0;
    for (double r : returns) {
        if (!std::isfinite(r))
            continue;
        squares += r * r;
        ++count;
    }
    return count ? std::max(squares / static_cast<double>(count), 1e-14) : 1e-14;
}

math::BrentResult estimate_lambda(const std::vector<double>& returns, std::size_t burn, double seed,
                                  int max_iterations) {
    auto loss = [&](double lambda) {
        if (!(std::isfinite(seed) && seed > 0.0))
            return 0.0;
        double variance = seed, total = 0.0;
        for (std::size_t i = burn; i < returns.size(); ++i) {
            const double r = returns[i];
            if (!std::isfinite(r))
                continue;
            total += std::log(variance) + r * r / variance;
            variance = std::max(update_variance(variance, r, lambda), 1e-300);
        }
        return total;
    };
    return math::brent_minimize(loss, 0.80, 0.999, 1e-7, max_iterations, true);
}

namespace {
// rescales the finite entries of v so that their mean square is 1; returns false if impossible
bool normalize_rms(std::vector<double>& v) {
    double ss = 0.0;
    int k = 0;
    for (double x : v)
        if (std::isfinite(x)) {
            ss += x * x;
            ++k;
        }
    if (k == 0 || !(ss > 0.0))
        return false;
    const double s = std::sqrt(ss / k);
    for (double& x : v)
        if (std::isfinite(x))
            x /= s;
    return true;
}
}  // namespace

std::vector<double> diurnal_profile(int bars_per_day, const std::vector<double>& returns,
                                    const std::vector<int>& slots) {
    const auto count = static_cast<std::size_t>(bars_per_day);
    std::vector<double> factors(count, 1.0);
    std::vector<double> magnitudes;
    for (double r : returns)
        if (std::isfinite(r))
            magnitudes.push_back(std::fabs(r));
    if (magnitudes.size() < 10)
        return factors;

    // Cap isolated shocks at the empirical 99.5th percentile.
    const auto q = std::min(magnitudes.size() - 1, static_cast<std::size_t>(0.995 * magnitudes.size()));
    std::nth_element(magnitudes.begin(), magnitudes.begin() + q, magnitudes.end());
    std::vector<double> sums(count);
    std::vector<int> observations(count);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const int slot = slots[i];
        if (slot < 0 || slot >= bars_per_day || !std::isfinite(returns[i]))
            continue;
        sums[slot] += std::min(std::fabs(returns[i]), magnitudes[q]);
        ++observations[slot];
    }
    for (std::size_t k = 0; k < count; ++k)
        factors[k] = observations[k] >= 5 && sums[k] > 0.0 ? sums[k] / observations[k]
                                                           : std::numeric_limits<double>::quiet_NaN();

    // Preserve both normalization passes used to fit and pool the original
    // profiles. The second pass can change the last bit even for one stock.
    if (!normalize_rms(factors) || !normalize_rms(factors))
        std::fill(factors.begin(), factors.end(), 1.0);
    for (double& factor : factors)
        if (!std::isfinite(factor))
            factor = 1.0;
    return factors;
}
}  // namespace risk::ewma
