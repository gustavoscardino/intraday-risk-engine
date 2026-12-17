#include "risk/garch.hpp"

#include <algorithm>
#include <cmath>

#include "risk/distributions.hpp"
#include "risk/optimize.hpp"

namespace risk::garch {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

double logistic(double x) {
    if (x >= 0.0)
        return 1.0 / (1.0 + std::exp(-x));
    const double e = std::exp(x);
    return e / (1.0 + e);
}

double logit(double p) {
    return std::log(p / (1.0 - p));
}

// Student-t log likelihood and derivatives with respect to omega, alpha, beta and nu.
// Grid scoring skips the gradient. BFGS uses it on each iteration.
double log_likelihood(const std::vector<double>& returns, const GarchParams& p, double backcast,
                      double* gradient = nullptr) {
    const double nu = p.nu;
    if (!(nu > 2.0) || !std::isfinite(nu))
        return -kInf;
    const double c = math::log_gamma(0.5 * (nu + 1.0)) - math::log_gamma(0.5 * nu) -
                     0.5 * std::log(math::kPi * (nu - 2.0));
    const double cprime =
        gradient ? 0.5 * (math::digamma(0.5 * (nu + 1.0)) - math::digamma(0.5 * nu)) - 0.5 / (nu - 2.0)
                 : 0.0;
    const double half_nu1 = 0.5 * (nu + 1.0), inv_nm2 = 1.0 / (nu - 2.0);
    double h = p.omega + (p.alpha + p.beta) * backcast;
    double dh_omega = 1.0, dh_alpha = backcast, dh_beta = backcast;
    double ll = 0.0;
    for (double y : returns) {
        if (!(h > 0.0) || !std::isfinite(h))
            return -kInf;
        const bool observed = std::isfinite(y);
        const double squared = observed ? y * y : h;
        if (observed) {
            const double x = squared * inv_nm2 / h;
            const double log_term = std::log(1.0 + x);
            ll += c - 0.5 * std::log(h) - half_nu1 * log_term;
            if (gradient) {
                const double r = x / (1.0 + x);
                const double gh = 0.5 * ((nu + 1.0) * r - 1.0) / h;
                gradient[0] += gh * dh_omega;
                gradient[1] += gh * dh_alpha;
                gradient[2] += gh * dh_beta;
                gradient[3] += cprime - 0.5 * log_term + half_nu1 * r * inv_nm2;
            }
        }
        if (gradient) {
            // A missing squared return contributes h and its derivative.
            const double carry = observed ? p.beta : p.alpha + p.beta;
            dh_omega = 1.0 + carry * dh_omega;
            dh_alpha = squared + carry * dh_alpha;
            dh_beta = h + carry * dh_beta;
        }
        h = p.omega + p.alpha * squared + p.beta * h;
    }
    return std::isfinite(ll) ? ll : -kInf;
}

// Optimize log omega, bounded persistence, alpha's share of persistence and bounded nu.
struct Transform {
    double pmax, nu_min, nu_range;

    GarchParams to_params(const std::vector<double>& u) const {
        GarchParams p;
        p.omega = std::exp(u[0]);
        const double persistence = pmax * logistic(u[1]);
        const double share = logistic(u[2]);
        p.alpha = share * persistence;
        p.beta = (1.0 - share) * persistence;
        p.nu = nu_min + nu_range * logistic(u[3]);
        return p;
    }

    std::vector<double> from_params(const GarchParams& p) const {
        const double persistence = std::clamp(p.alpha + p.beta, 1e-6, pmax * (1.0 - 1e-9));
        return {std::log(std::max(p.omega, 1e-300)), logit(persistence / pmax),
                logit(std::clamp(p.alpha / persistence, 1e-6, 1.0 - 1e-6)),
                logit(std::clamp((p.nu - nu_min) / nu_range, 1e-6, 1.0 - 1e-6))};
    }

    void chain(const std::vector<double>& u, const GarchParams& p, const double* g,
               std::vector<double>& gu) const {
        const double sp = logistic(u[1]), share = logistic(u[2]), sn = logistic(u[3]);
        const double persistence = pmax * sp;
        gu[0] = g[0] * p.omega;
        gu[1] = (g[1] * share + g[2] * (1.0 - share)) * (persistence * (1.0 - sp));
        gu[2] = (g[1] - g[2]) * persistence * share * (1.0 - share);
        gu[3] = g[3] * nu_range * sn * (1.0 - sn);
    }
};
}  // namespace

const char* to_string(FitStatus s) {
    switch (s) {
    case FitStatus::Ok:
        return "ok";
    case FitStatus::NotConverged:
        return "not_converged";
    case FitStatus::InsufficientData:
        return "insufficient_data";
    case FitStatus::DegenerateData:
        return "degenerate_data";
    case FitStatus::NumericalError:
        return "numerical_error";
    }
    return "unknown";
}

// Likelihood

static double garch_backcast(const double* resid, size_t n) {
    double num = 0.0, den = 0.0, w = 1.0;
    int used = 0;
    for (size_t i = 0; i < n && used < 75; ++i) {
        if (!std::isfinite(resid[i]))
            continue;
        num += w * resid[i] * resid[i];
        den += w;
        w *= 0.94;
        ++used;
    }
    return den > 0.0 ? num / den : kNaN;
}

static double next_variance(const double* y, size_t n, const GarchParams& p, double backcast) {
    double h = p.omega + (p.alpha + p.beta) * backcast;
    for (size_t t = 0; t < n; ++t) {
        const double e = y[t] - p.mu;
        const double e2 = std::isfinite(e) ? e * e : h;
        h = p.omega + p.alpha * e2 + p.beta * h;
    }
    return h;
}

// Estimation

FitResult fit_garch(const std::vector<double>& returns, const FitOptions& opt) {
    FitResult res;
    const auto n = returns.size();
    const auto* y = returns.data();
    // Descriptive statistics on finite observations
    size_t nf = 0;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i)
        if (std::isfinite(y[i])) {
            sum += y[i];
            ++nf;
        }
    if (nf < static_cast<size_t>(opt.min_obs)) {
        res.status = FitStatus::InsufficientData;
        res.message = "not enough finite observations";
        return res;
    }
    const double dnf = static_cast<double>(nf);
    const double mean = sum / dnf;
    double ss_c = 0.0, ss_0 = 0.0;
    for (size_t i = 0; i < n; ++i)
        if (std::isfinite(y[i])) {
            ss_c += (y[i] - mean) * (y[i] - mean);
            ss_0 += y[i] * y[i];
        }
    const double sd = std::sqrt(ss_c / dnf);
    // A series without variation (e.g. a frozen price) carries no volatility information.
    if (!std::isfinite(sd) || !(sd > 1e-10 * std::fabs(mean)) || sd < 1e-150) {
        res.status = FitStatus::DegenerateData;
        res.message = "zero or non-finite variance";
        return res;
    }
    const double scale = std::sqrt(ss_0 / dnf);
    std::vector<double> ys(n);
    double vbar = 0.0;
    for (size_t i = 0; i < n; ++i) {
        ys[i] = y[i] / scale;
        if (std::isfinite(ys[i]))
            vbar += ys[i] * ys[i];
    }
    vbar /= dnf;
    const double bc = garch_backcast(ys.data(), n);
    Transform tf{opt.max_persistence, opt.nu_min, opt.nu_max - opt.nu_min};
    const double inv_nf = 1.0 / dnf;

    math::ObjectiveFn objective = [&](const std::vector<double>& u, std::vector<double>& gu) -> double {
        const GarchParams th = tf.to_params(u);
        double gn[4]{};
        const double ll = log_likelihood(ys, th, bc, gn);
        if (!std::isfinite(ll))
            return kInf;
        tf.chain(u, th, gn, gu);
        for (double& v : gu)
            v *= -inv_nf;
        return -ll * inv_nf;
    };
    auto value_only = [&](const GarchParams& th) {
        const double ll = log_likelihood(ys, th, bc);
        return std::isfinite(ll) ? -ll * inv_nf : kInf;
    };

    // Starting values: grid over (alpha, beta) with nu = 8
    struct Start {
        double f;
        std::vector<double> u;
    };

    std::vector<Start> grid;
    static constexpr double kAB[][2] = {{0.02, 0.97}, {0.05, 0.93}, {0.08, 0.90},
                                        {0.10, 0.85}, {0.15, 0.80}, {0.05, 0.80},
                                        {0.20, 0.60}, {0.03, 0.80}, {0.10, 0.60}};
    for (const auto& ab : kAB) {
        GarchParams p;
        p.alpha = ab[0];
        p.beta = ab[1];
        p.omega = vbar * (1.0 - ab[0] - ab[1]);
        p.nu = 8.0;
        std::vector<double> u = tf.from_params(p);
        grid.push_back({value_only(tf.to_params(u)), std::move(u)});
    }
    std::sort(grid.begin(), grid.end(), [](const Start& a, const Start& b) { return a.f < b.f; });

    // BFGS runs; keep the best
    math::BfgsOptions bo;
    bo.max_iter = opt.max_iter;
    bo.grad_tol = opt.grad_tol;
    math::BfgsResult best;
    best.f = kInf;
    const int n_grid_runs = std::max(1, opt.n_starts);
    for (int i = 0; i < n_grid_runs && i < static_cast<int>(grid.size()); ++i) {
        const Start& start = grid[static_cast<size_t>(i)];
        if (!std::isfinite(start.f))
            break;
        math::BfgsResult r = math::minimize_bfgs(objective, start.u, bo);
        if (std::isfinite(r.f) &&
            (r.f < best.f - 1e-12 || (!best.converged && r.converged && r.f <= best.f + 1e-12)))
            best = std::move(r);
    }
    if (!std::isfinite(best.f) || best.x.size() != 4) {
        res.status = FitStatus::NumericalError;
        res.message = "likelihood could not be evaluated at any starting point";
        return res;
    }

    // Back to original units
    const GarchParams ths = tf.to_params(best.x);
    res.params = ths;
    res.params.omega = ths.omega * scale * scale;
    res.status = best.converged ? FitStatus::Ok : FitStatus::NotConverged;
    res.message = best.converged                   ? "converged"
                  : best.iterations >= bo.max_iter ? "iteration limit reached"
                                                   : "line search failed before convergence";
    res.next_variance = next_variance(y, n, res.params, bc * scale * scale);
    return res;
}

void GarchFilter::reset(const GarchParams& p, double next_variance) {
    p_ = p;
    h_ = next_variance;
}

void GarchFilter::update(double y) {
    if (!std::isfinite(y)) {
        h_ = p_.omega + (p_.alpha + p_.beta) * h_;
        return;
    }
    const double e = y - p_.mu;
    h_ = p_.omega + p_.alpha * (e * e) + p_.beta * h_;
}

}  // namespace risk::garch
