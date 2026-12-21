// Special functions and probability distributions for the replay and web tail calculator.
//
// Everything here is self-contained (no external dependencies), thread-safe
// (no global state such as `signgam`) and accurate to ~1e-13 relative error in the ranges
// used by the risk engine (Student-t CDF/quantile: a few 1e-14 for every nu; binomial CDF
// for n ~ 1e5: ~1e-10, ample for the traffic light).
#pragma once

#include "risk/optimize.hpp"

#include <cstddef>
#include <vector>

namespace risk::math {

inline constexpr double kPi = 3.14159265358979323846264338327950288;
inline constexpr double kLn2Pi = 1.83787706640934548356065947281123527;  // ln(2*pi)
inline constexpr double kInvSqrt2Pi = 0.39894228040143267793994605993438187;

// Gamma family
double log_gamma(double x);  // ln Gamma(x), x > 0 (Lanczos, thread-safe)
double digamma(double x);    // psi(x) = d/dx ln Gamma(x), x > 0

// Regularized incomplete beta I_x(a, b), a, b > 0, x in [0, 1].
double inc_beta(double a, double b, double x);

// Regularized upper incomplete gamma Q(a, x), a > 0, x >= 0.
double inc_gamma_upper(double a, double x);

// Normal
double norm_pdf(double x);
double norm_cdf(double x);
double norm_ppf(double p);  // inverse CDF, p in (0, 1)

// Student-t
// "Classic" Student-t with nu degrees of freedom (variance nu / (nu - 2)).
double t_pdf(double x, double nu);
double t_log_pdf(double x, double nu);
double t_cdf(double x, double nu);
double t_ppf(double p, double nu);  // inverse CDF, p in (0, 1), nu > 0

// Standardized Student-t: unit variance, requires nu > 2.
//   Z = T * sqrt((nu - 2) / nu),  T ~ t(nu)
double std_t_ppf(double p, double nu);

// Chi-square
double chi2_sf(double x, double df);  // survival function P(X > x)

enum class Dist { Normal, StudentT };

struct TailFactors {
    double confidence = 0.0;
    double var = 0.0;  // q_c
    double es = 0.0;   // e_c (>= q_c)
};

// nu is ignored for Dist::Normal; a non-finite nu with StudentT falls back to Normal.
TailFactors tail_factors(Dist dist, double nu, double confidence);

// Fit the degrees of freedom of a unit-variance Student-t to standardized returns.
BrentResult fit_unit_t_nu(const std::vector<double>& u, double nu_min, double nu_max,
                          int max_iterations);

}  // namespace risk::math
