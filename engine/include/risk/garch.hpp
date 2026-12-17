// GARCH(1,1) with zero mean and standardized Student-t innovations.
//
//   y_t     = eps_t,         eps_t = sqrt(h_t) * z_t,   z_t ~ iid D(0, 1)
//   h_t     = omega + alpha * eps_{t-1}^2 + beta * h_{t-1}
//
// D is the unit-variance Student-t with nu > 2 degrees of freedom.
// Constraints: omega > 0, alpha >= 0, beta >= 0, alpha + beta < 1.
//
// The recursion is started with eps_{-1}^2 = h_{-1} = backcast, where backcast is an
// exponentially weighted average (0.94) of the first min(75, T) squared residuals
// (the same convention as the Python `arch` package, which allows cross-checking).
//
// Missing observations (NaN) are supported both in estimation and online filtering:
// the unobserved eps_t^2 is replaced by its conditional expectation h_t.
#pragma once

#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace risk::garch {

struct GarchParams {
    double mu = 0.0;  // Fixed at zero in the replay and reported in params_daily.csv.
    double omega = 0.0;
    double alpha = 0.0;
    double beta = 0.0;
    double nu = std::numeric_limits<double>::infinity();
};

// Estimation

struct FitOptions {
    int max_iter = 400;
    double grad_tol = 1e-7;            // on the mean log-likelihood of standardized data
    double max_persistence = 0.99995;  // alpha + beta upper bound
    double nu_min = 2.1;
    double nu_max = 300.0;
    int min_obs = 100;
    int n_starts = 2;  // cold start: BFGS runs from the best `n_starts` grid points
};

enum class FitStatus { Ok, NotConverged, InsufficientData, DegenerateData, NumericalError };
const char* to_string(FitStatus s);

struct FitResult {
    FitStatus status = FitStatus::NumericalError;
    GarchParams params;
    double next_variance = std::numeric_limits<double>::quiet_NaN();  // h_T (forecast)
    std::string message;

    bool usable() const { return status == FitStatus::Ok || status == FitStatus::NotConverged; }
};

FitResult fit_garch(const std::vector<double>& returns, const FitOptions& opt = {});

// Online filter

// O(1) per observation. Holds h_{t+1}, the variance of the *next* observation.
class GarchFilter {
public:
    void reset(const GarchParams& p, double next_variance);

    // Missing observations propagate the conditional expectation.
    void update(double y);

    const GarchParams& params() const { return p_; }

    double variance() const { return h_; }  // h_{t+1}

    double mean() const { return p_.mu; }

private:
    GarchParams p_;
    double h_ = std::numeric_limits<double>::quiet_NaN();
};

}  // namespace risk::garch
