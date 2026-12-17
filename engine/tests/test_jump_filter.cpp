#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "risk/jump_filter.hpp"

using namespace risk;

namespace {
int g_checks = 0, g_failures = 0;
#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        ++g_checks;                                                                                     \
        if (!(cond)) {                                                                                  \
            ++g_failures;                                                                               \
            std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                             \
        }                                                                                               \
    } while (0)

void jump_filter_decisions_are_causal() {
    // 4 stocks, 28 bars a day, a random walk; day 5: a bad tick on A (reverts), a lasting shift on B,
    // the four together (market move)
    const size_t n = 4, K = 28, days = 6;
    std::mt19937_64 rng(11);
    std::normal_distribution<double> z(0.0, 0.002);
    std::vector<double> open, close;
    std::vector<double> px(n, 50.0);
    for (size_t d = 0; d < days; ++d)
        for (size_t k = 0; k < K; ++k)
            for (size_t i = 0; i < n; ++i) {
                open.push_back(px[i]);
                px[i] *= std::exp(z(rng));
                if (d == 5 && k == 10 && i == 1)
                    px[i] *= 1.06;  // genuine, lasting
                if (d == 5 && k == 20)
                    px[i] *= 0.94;  // the market falls
                close.push_back(px[i]);
                if (d == 5 && k == 5 && i == 0)
                    close.back() *= 1.07;  // wrong print, next bar back
            }
    auto run = [&](std::vector<double> c, JumpFilter& f) {
        for (size_t t = 0; t < days * K; ++t)
            f.apply(t, std::to_string(t), static_cast<int>(t / K), static_cast<int>(t % K), &open[t * n],
                    &c[t * n]);
        return c;
    };
    JumpFilter f({"A", "B", "C", "D"}, static_cast<int>(K));
    const std::vector<double> out = run(close, f);
    const size_t day5 = 5 * K;
    CHECK(std::isnan(out[(day5 + 5) * n + 0]) && out[(day5 + 6) * n + 0] == close[(day5 + 6) * n + 0]);
    CHECK(std::isnan(out[(day5 + 10) * n + 1]) &&
          out[(day5 + 11) * n + 1] == close[(day5 + 11) * n + 1]);
    for (size_t i = 0; i < n; ++i)
        CHECK(out[(day5 + 20) * n + i] == close[(day5 + 20) * n + i]);
    const JumpFilter::Counts c = f.counts();
    CHECK(c.held == 2 && c.bad_ticks == 1 && c.accepted == 1 && c.market_moves == 4);
    CHECK(f.accepted().size() == 1 && f.accepted()[0].bar == day5 + 11 && f.accepted()[0].asset == 1);
    CHECK(std::fabs(f.accepted()[0].ret -
                    std::log(close[(day5 + 11) * n + 1] / close[(day5 + 9) * n + 1])) < 1e-15);
    // a different future leaves every earlier decision as it was
    std::vector<double> other = close;
    for (size_t k = (day5 + 8) * n; k < other.size(); ++k)
        other[k] *= 1.2;
    JumpFilter f2({"A", "B", "C", "D"}, static_cast<int>(K));
    const std::vector<double> out2 = run(other, f2);
    bool same = true;
    for (size_t k = 0; k < (day5 + 8) * n; ++k)
        same = same && ((std::isnan(out[k]) && std::isnan(out2[k])) || out[k] == out2[k]);
    CHECK(same);
}
}  // namespace

int main() {
    jump_filter_decisions_are_causal();
    std::printf("risk: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
