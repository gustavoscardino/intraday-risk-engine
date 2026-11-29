#pragma once

#include <limits>

namespace riskcommon {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// Losses as positive numbers (money).
struct RiskMeasure {
    double confidence = 0.0;
    double var = kNaN;
    double es = kNaN;
};

// Standardized distribution of the forecast: a unit-variance Student t (Normal when nu is
// infinite), optionally with a generalized Pareto left tail: P(L > u0 + y) = theta (1 + xi y /
// beta)^(-1/xi) for the standardized loss L = -Z beyond the threshold u0.
struct Shape {
    double nu = kInf;
    bool gpd = false;
    double u0 = 0.0, beta = 1.0, xi = 0.0, theta = 0.0;
};

}  // namespace riskcommon
