// Quasi-Newton (BFGS) minimizer with a strong-Wolfe line search.
//
// Designed for small, smooth problems (<= ~10 parameters) such as GARCH
// maximum likelihood. The objective may return +inf / NaN outside its domain;
// the line search treats such points as "too far" and backtracks.
#pragma once

#include <functional>
#include <cmath>
#include <vector>

namespace risk::math {

// Evaluates f(x) and writes the gradient into g (same size as x).
using ObjectiveFn = std::function<double(const std::vector<double>& x, std::vector<double>& g)>;

struct BfgsOptions {
    int max_iter = 400;
    double grad_tol = 1e-8;    // stop when ||g||_inf <= grad_tol
    double f_rel_tol = 1e-14;  // ... or relative decrease below this for 5 iterations
    double c1 = 1e-4;          // Armijo constant
    double c2 = 0.9;           // curvature constant
    int max_line_search = 40;
};

struct BfgsResult {
    std::vector<double> x;
    double f = 0.0;
    int iterations = 0;
    bool converged = false;
};

BfgsResult minimize_bfgs(const ObjectiveFn& fn, std::vector<double> x0, const BfgsOptions& opt = {});

struct BrentResult {
    double value;
    bool converged;
};

// Brent minimization. Preserve the EWMA estimator's positive step on ties
// and its handling of non-finite loss values.

template <class F>
BrentResult brent_minimize(F&& f, double a, double b, double tol, int max_iterations,
                           bool positive_ties = false) {
    const double golden = 0.3819660112501051;
    double x = a + golden * (b - a), w = x, v = x;
    double fx = f(x);
    if (!positive_ties && !std::isfinite(fx))
        fx = HUGE_VAL;  // a NaN start would block every comparison
    double fw = fx, fv = fx;
    double d = 0.0, e = 0.0;
    for (int it = 0; it < max_iterations; ++it) {
        const double m = 0.5 * (a + b);
        const double tol1 = tol * std::fabs(x) + 1e-12;
        const double tol2 = 2.0 * tol1;
        if (std::fabs(x - m) <= tol2 - 0.5 * (b - a))
            return {x, true};
        bool golden_step = true;
        if (std::fabs(e) > tol1) {  // try parabolic interpolation
            double r = (x - w) * (fx - fv);
            double q = (x - v) * (fx - fw);
            double p = (x - v) * q - (x - w) * r;
            q = 2.0 * (q - r);
            if (q > 0.0)
                p = -p;
            q = std::fabs(q);
            const double e_prev = e;
            e = d;
            if (std::fabs(p) < std::fabs(0.5 * q * e_prev) && p > q * (a - x) && p < q * (b - x)) {
                d = p / q;
                const double u = x + d;
                if (u - a < tol2 || b - u < tol2)
                    d = (x < m || (positive_ties && x == m)) ? tol1 : -tol1;
                golden_step = false;
            }
        }
        if (golden_step) {
            e = (x < m) ? b - x : a - x;
            d = golden * e;
        }
        const double u =
            (std::fabs(d) >= tol1) ? x + d : x + (d > 0 || (positive_ties && d == 0) ? tol1 : -tol1);
        double fu = f(u);
        if (!positive_ties && !std::isfinite(fu))
            fu = HUGE_VAL;
        if (fu <= fx) {
            (u < x ? b : a) = x;
            v = w;
            fv = fw;
            w = x;
            fw = fx;
            x = u;
            fx = fu;
        } else {
            (u < x ? a : b) = u;
            if (fu <= fw || w == x) {
                v = w;
                fv = fw;
                w = u;
                fw = fu;
            } else if (fu <= fv || v == x || v == w) {
                v = u;
                fv = fu;
            }
        }
    }
    return {x, false};
}

}  // namespace risk::math
