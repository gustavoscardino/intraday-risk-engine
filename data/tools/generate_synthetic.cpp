// Reproduce the 150-session study dataset without linking the forecasting
// engine. Adapted from the original simulator at 39bd787. Draw order determines
// every subsequent bar, including the random draws during the two halted
// intervals.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr int kDays = 150;
constexpr std::uint64_t kSeed = 20260302;
constexpr int kBarsPerDay = 28;  // 10:00 -> 17:00
constexpr int kOpenMinute = 600;
constexpr int kBarMinutes = 15;
constexpr int kSteps = 15;  // 1-minute steps inside a bar (high/low via Brownian bridge)

// Deterministic random numbers (xoshiro256** + own transforms).
// std::normal_distribution & co. are implementation-defined, so they would
// produce a different synthetic dataset on each standard library; these
// generators do not (up to last-bit differences of std::log/std::sqrt between
// math libraries).
class Rng {
public:
    explicit Rng(std::uint64_t seed) {
        for (auto& s : s_)
            s = splitmix64(seed);
    }

    std::uint64_t next_u64() {
        const std::uint64_t result = rotl(s_[1] * 5, 7) * 9;
        const std::uint64_t t = s_[1] << 17;
        s_[2] ^= s_[0];
        s_[3] ^= s_[1];
        s_[1] ^= s_[2];
        s_[0] ^= s_[3];
        s_[2] ^= t;
        s_[3] = rotl(s_[3], 45);
        return result;
    }

    // Uniform in (0, 1): never returns exactly 0 or 1. 52 random bits plus a
    // half-step: the largest value is 1 - 2^-53, which is representable (with 53
    // bits plus 0.5 the largest value would round to 1.0).
    double uniform() { return (static_cast<double>(next_u64() >> 12) + 0.5) * 0x1.0p-52; }

    // Standard Normal (Marsaglia polar method).
    double normal() {
        if (has_spare_) {
            has_spare_ = false;
            return spare_;
        }
        double u, v, s;
        do {
            u = 2.0 * uniform() - 1.0;
            v = 2.0 * uniform() - 1.0;
            s = u * u + v * v;
        } while (s >= 1.0 || s == 0.0);
        const double m = std::sqrt(-2.0 * std::log(s) / s);
        spare_ = v * m;
        has_spare_ = true;
        return u * m;
    }

    // Gamma(shape, 1) (Marsaglia & Tsang, 2000).
    double gamma(double shape) {
        if (shape < 1.0)
            return gamma(shape + 1.0) * std::pow(uniform(), 1.0 / shape);
        const double d = shape - 1.0 / 3.0, c = 1.0 / std::sqrt(9.0 * d);
        for (;;) {
            double x, v;
            do {
                x = normal();
                v = 1.0 + c * x;
            } while (v <= 0.0);
            v = v * v * v;
            const double u = uniform();
            if (u < 1.0 - 0.0331 * x * x * x * x)
                return d * v;
            if (std::log(u) < 0.5 * x * x + d * (1.0 - v + std::log(v)))
                return d * v;
        }
    }

    // Unit-variance Student-t with nu > 2 degrees of freedom (+inf => Normal).
    double std_t(double nu) {
        if (!std::isfinite(nu))
            return normal();
        const double chi2 = 2.0 * gamma(0.5 * nu);
        return normal() / std::sqrt(chi2 / nu) * std::sqrt((nu - 2.0) / nu);
    }

private:
    static std::uint64_t splitmix64(std::uint64_t& x) {
        std::uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }

    static std::uint64_t rotl(std::uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

    std::uint64_t s_[4];
    double spare_ = 0.0;
    bool has_spare_ = false;
};

struct BarRow {
    std::string time, ticker;
    double open, high, low, close, volume;
    int day, slot;
};

struct ScenarioEvent {
    int day;
    std::string timestamp, text;
};

struct SyntheticMarket {
    std::vector<BarRow> rows, degraded_rows;
    std::vector<ScenarioEvent> events;
    std::vector<std::string> truth_lines;
};

struct AssetDef {
    const char* ticker;
    const char* name;
    const char* sector;
    int sector_id;
    double price0;
    double beta;        // loading on the market factor
    double gamma;       // loading on the sector factor
    double idio_daily;  // idiosyncratic daily volatility
    double alpha, persistence, nu;
    double base_volume;
};

// Fictitious companies (names and tickers invented for this project). XVAR3,
// XTEL3 and XIMB3 trade at low prices, where the R$ 0.01 tick is a large
// fraction of a 15-min move.
const AssetDef kAssets[] = {
    {"XPET3", "Austral Petroleum", "Energy", 0, 38.50, 1.15, 1.00, 0.0130, 0.07, 0.975, 5.0, 420000},
    {"XELE3", "Blue Ridge Power", "Energy", 0, 42.10, 0.60, 0.70, 0.0090, 0.05, 0.980, 8.0, 150000},
    {"XBAN4", "Horizon Bank", "Financials", 1, 31.20, 1.05, 1.00, 0.0100, 0.06, 0.980, 6.0, 380000},
    {"XSEG3", "Watchtower Insurance", "Financials", 1, 27.80, 0.80, 0.80, 0.0110, 0.05, 0.970, 9.0,
     120000},
    {"XMIN3", "Golden Valley Mining", "Materials", 2, 64.30, 1.20, 1.00, 0.0140, 0.08, 0.975, 5.0,
     300000},
    {"XSID3", "North Iron Steel", "Materials", 2, 18.90, 1.35, 1.10, 0.0180, 0.09, 0.970, 4.5, 260000},
    {"XVAR3", "Good Price Retail", "Consumer", 3, 5.90, 1.40, 0.90, 0.0200, 0.10, 0.965, 4.0, 900000},
    {"XCON3", "Southern Foods", "Consumer", 3, 22.60, 0.75, 0.80, 0.0095, 0.05, 0.985, 8.0, 140000},
    {"XTEC3", "Tecnova Systems", "Technology", 4, 48.70, 1.30, 1.10, 0.0170, 0.08, 0.970, 5.0, 220000},
    {"XTEL3", "TeleSouth Communications", "Technology", 4, 3.20, 0.65, 0.60, 0.0090, 0.04, 0.985, 10.0,
     960000},
    {"XAGR3", "AgroFields", "Materials", 2, 25.90, 0.85, 0.70, 0.0120, 0.06, 0.975, 6.0, 110000},
    {"XPAP3", "Ipe Pulp and Paper", "Materials", 2, 52.40, 0.90, 0.80, 0.0110, 0.05, 0.980, 7.0, 130000},
    {"XSAU3", "Integral Health", "Consumer", 3, 33.60, 0.95, 0.60, 0.0130, 0.06, 0.975, 6.0, 170000},
    {"XIMB3", "Concrete Realty", "Consumer", 3, 4.80, 1.25, 0.90, 0.0160, 0.08, 0.970, 5.0, 640000},
    {"XLOG3", "LogSouth Transport", "Technology", 4, 21.50, 1.10, 0.80, 0.0140, 0.07, 0.975, 6.0,
     150000},
};
constexpr int kN = sizeof(kAssets) / sizeof(kAssets[0]);
constexpr int kSectors = 5;

// GJR-GARCH(1,1)-t on the deseasonalized scale (gamma = 0: plain GARCH).
struct Vol {
    double omega, alpha, gamma, beta, nu, h;

    static Vol make(double daily_vol, double alpha, double gamma, double persistence, double nu) {
        const double v = daily_vol * daily_vol / kBarsPerDay;  // unconditional bar variance
        return {v * (1.0 - persistence), alpha, gamma, persistence - alpha - 0.5 * gamma, nu, v};
    }

    double draw(Rng& rng) const { return std::sqrt(h) * rng.std_t(nu); }

    void update(double e, double omega_mult = 1.0) {
        h = omega * omega_mult + (alpha + (e < 0.0 ? gamma : 0.0)) * e * e + beta * h;
    }
};

// Scenario parameters
constexpr int kStressStart = 95,
              kStressEnd = 104;  // elevated market volatility regime
constexpr double kStressOmegaMult = 4.0;
constexpr double kCrashZ = -9.0;              // market shock at the open of kStressStart
constexpr int kJumpDay = 120, kJumpBar = 12;  // earnings shock on XVAR3
constexpr double kJumpReturn = -0.09;

// Weekdays and B3 closures in the study period (March through October 2026).
std::vector<std::string> trading_days() {
    using namespace std::chrono;
    std::vector<std::string> dates;
    for (sys_days day = 2026y / March / 2; dates.size() < kDays; day += days{1}) {
        if (weekday{day} == Saturday || weekday{day} == Sunday)
            continue;
        if (day == 2026y / April / 3 || day == 2026y / April / 21 || day == 2026y / May / 1 ||
            day == 2026y / June / 4 || day == 2026y / September / 7)
            continue;
        const year_month_day date{day};
        char stamp[32];
        std::snprintf(stamp, sizeof stamp, "%04d-%02u-%02u", int(date.year()), unsigned(date.month()),
                      unsigned(date.day()));
        dates.emplace_back(stamp);
    }
    return dates;
}

std::string timestamp(const std::string& day, int minute) {
    char time[32];
    std::snprintf(time, sizeof time, " %02d:%02d:00", minute / 60, minute % 60);
    return day + time;
}

double round2(double v) {
    return std::round(v * 100.0) / 100.0;
}

// The archived degraded feed has its own random stream. The separate Python
// injector generates the individual fault experiments used in the evaluation.
void degrade(SyntheticMarket& mk, const std::vector<std::string>& days) {
    Rng drng(kSeed ^ 0xDE6EADEDULL);
    constexpr int stale_day = 130;

    struct Spike {
        int day, bar;
        const char* ticker;
        double mult;
    };

    const Spike spikes[] = {{88, 14, "XPET3", 1.07}, {102, 5, "XBAN4", 0.93}, {140, 20, "XTEC3", 1.10}};
    double stale_price = 0.0;
    auto& deg = mk.degraded_rows;
    deg.reserve(mk.rows.size() + mk.rows.size() / 100);
    for (auto row : mk.rows) {
        const int d = row.day, k = row.slot;
        if (row.ticker == "XCON3" && d == stale_day) {  // frozen quote between bars 8 and 17
            if (k == 7)
                stale_price = row.close;
            if (k >= 8 && k <= 17) {
                row.open = row.high = row.low = row.close = stale_price;
                row.volume = 0;
            }
        }
        for (const Spike& sp : spikes)
            if (d == sp.day && k == sp.bar && row.ticker == sp.ticker) {
                row.close = round2(row.close * sp.mult);  // bad tick on the close only
                row.high = std::max(row.high, row.close);
                row.low = std::min(row.low, row.close);
            }
        if (drng.uniform() < 0.004)
            continue;  // missing row
        deg.push_back(row);
        if (drng.uniform() < 0.003)
            deg.push_back(row);  // duplicate
    }
    for (size_t r = 1; r + kN < deg.size(); ++r)  // local out-of-order delivery
        if (drng.uniform() < 0.002)
            std::swap(deg[r], deg[r + kN]);
    mk.events.push_back({stale_day, timestamp(days[stale_day], kOpenMinute + 8 * kBarMinutes),
                         "[degraded feed only] XCON3 price frozen for bars 8-17"});
    for (const Spike& sp : spikes)
        mk.events.push_back({sp.day, timestamp(days[sp.day], kOpenMinute + (sp.bar + 1) * kBarMinutes),
                             std::string("[degraded feed only] bad tick on ") + sp.ticker + " close"});
}

// Each stock has its own U-shaped profile with a mean squared factor of one.
auto intraday_profiles(Rng& rng, std::array<double, kN>& bend) {
    std::array<std::array<double, kBarsPerDay>, kN> profiles;
    for (int i = 0; i < kN; ++i) {
        bend[i] = 0.75 + 0.5 * rng.uniform();
        double sum_squares = 0;
        for (int k = 0; k < kBarsPerDay; ++k) {
            const double base =
                1.0 + 0.9 * std::exp(-k / 2.2) + 0.4 * std::exp(-(kBarsPerDay - 1 - k) / 2.5);
            const double factor = std::pow(base, bend[i]);
            profiles[i][k] = factor;
            sum_squares += factor * factor;
        }
        for (double& factor : profiles[i])
            factor /= std::sqrt(sum_squares / kBarsPerDay);
    }
    return profiles;
}

void record_parameters(SyntheticMarket& mk, const Vol& mkt, const std::array<Vol, kSectors>& sect,
                       const std::array<Vol, kN>& idio, const std::array<double, kN>& bend) {
    char buf[256];
    mk.truth_lines.push_back("process,market_beta,sector_loading,daily_vol,alpha,"
                             "gamma_leverage,beta,nu,diurnal_bend");
    std::snprintf(buf, sizeof buf, "market,,,0.0130,%.3f,%.3f,%.3f,5,", mkt.alpha, mkt.gamma, mkt.beta);
    mk.truth_lines.push_back(buf);
    for (int j = 0; j < kSectors; ++j) {
        std::snprintf(buf, sizeof buf, "sector_%d,,,0.0070,%.3f,%.3f,%.3f,7,", j, sect[j].alpha,
                      sect[j].gamma, sect[j].beta);
        mk.truth_lines.push_back(buf);
    }
    for (int i = 0; i < kN; ++i) {
        const AssetDef& a = kAssets[i];
        std::snprintf(buf, sizeof buf, "idio_%s,%.2f,%.2f,%.4f,%.3f,%.3f,%.3f,%.1f,%.3f", a.ticker,
                      a.beta, a.gamma, a.idio_daily, idio[i].alpha, idio[i].gamma, idio[i].beta, a.nu,
                      bend[i]);
        mk.truth_lines.push_back(buf);
    }
    mk.truth_lines.push_back("# idiosyncratic regimes: agitated state multiplies omega by 3; daily "
                             "switching "
                             "probabilities calm->agitated 0.03, agitated->calm 0.15");
    mk.truth_lines.push_back("# auctions: opening jump N(0, 0.5%) with prob. "
                             "0.2; closing jump N(0, 0.3%) with prob. 0.3");
}

SyntheticMarket generate_market() {
    SyntheticMarket mk;
    Rng rng(kSeed);

    std::array<double, kN> bend;
    const auto profile = intraday_profiles(rng, bend);

    Vol mkt = Vol::make(0.013, 0.025, 0.05, 0.985, 5.0);
    std::array<Vol, kSectors> sect;
    for (auto& g : sect)
        g = Vol::make(0.007, 0.03, 0.04, 0.980, 7.0);
    std::array<Vol, kN> idio;
    for (int i = 0; i < kN; ++i) {
        const AssetDef& a = kAssets[i];
        idio[i] = Vol::make(a.idio_daily, 0.5 * a.alpha, a.alpha, a.persistence, a.nu);
    }
    std::vector<int> regime(kN, 0);  // 0 calm, 1 agitated
    constexpr double kAgitatedMult = 3.0, kP01 = 0.03, kP10 = 0.15;

    const auto days = trading_days();
    double logp[kN];
    for (int i = 0; i < kN; ++i)
        logp[i] = std::log(kAssets[i].price0);
    mk.rows.reserve(static_cast<size_t>(kDays) * kBarsPerDay * kN);

    for (int d = 0; d < kDays; ++d) {
        const auto& day = days[d];
        if (d > 0) {  // Overnight gaps affect opening prices only.
            const double gm = 0.006 * rng.std_t(5.0);
            for (int i = 0; i < kN; ++i)
                logp[i] += kAssets[i].beta * gm + 0.005 * rng.std_t(5.0);
        }
        for (int i = 0; i < kN; ++i) {
            const double u = rng.uniform();
            if (regime[i] == 0 && u < kP01)
                regime[i] = 1;
            else if (regime[i] == 1 && u < kP10)
                regime[i] = 0;
        }
        const bool stress = d >= kStressStart && d <= kStressEnd;
        for (int k = 0; k < kBarsPerDay; ++k) {
            const int close_min = kOpenMinute + (k + 1) * kBarMinutes;
            const auto ts = timestamp(day, close_min);
            const bool halted = d == kStressStart && (k == 1 || k == 2);  // circuit breaker

            double f = mkt.draw(rng);
            if (d == kStressStart && k == 0) {
                f = kCrashZ * std::sqrt(mkt.h);
                mk.events.push_back({d, ts,
                                     "market crash: factor shock of -9 conditional std devs; elevated "
                                     "market volatility regime until day " +
                                         std::to_string(kStressEnd)});
                mk.events.push_back({d, timestamp(day, close_min + 2 * kBarMinutes),
                                     "circuit breaker: trading halted for two bars (no "
                                     "prints at 10:30 and 10:45)"});
            }
            double g[kSectors];
            for (int j = 0; j < kSectors; ++j)
                g[j] = sect[j].draw(rng);
            for (int i = 0; i < kN; ++i) {
                const AssetDef& a = kAssets[i];
                const double sk = profile[i][k];
                double e = idio[i].draw(rng);
                double jump = 0.0;
                if (d == kJumpDay && k == kJumpBar && std::string_view(a.ticker) == "XVAR3") {
                    e = kJumpReturn / sk;
                    mk.events.push_back(
                        {d, ts, "XVAR3 earnings shock: -9% idiosyncratic move in one bar"});
                }
                if (k == 0 && rng.uniform() < 0.2)
                    jump = 0.005 * rng.normal();  // opening auction
                if (k == kBarsPerDay - 1 && rng.uniform() < 0.3)
                    jump = 0.003 * rng.normal();  // closing call
                const double bar_sd =
                    sk * std::sqrt(a.beta * a.beta * mkt.h + a.gamma * a.gamma * sect[a.sector_id].h +
                                   idio[i].h);
                const double r = sk * (a.beta * f + a.gamma * g[a.sector_id] + e) + jump;

                // Brownian bridge for the 1-minute path from open to close
                const double step = bar_sd / std::sqrt(static_cast<double>(kSteps));
                double w[kSteps + 1];
                w[0] = 0.0;
                for (int m = 1; m <= kSteps; ++m)
                    w[m] = w[m - 1] + step * rng.normal();
                const double o = logp[i];
                logp[i] = o + r;

                const double po = round2(std::exp(o)), pc = round2(std::exp(logp[i]));
                double hi = std::max(po, pc), lo = std::min(po, pc);
                for (int m = 1; m < kSteps; ++m) {
                    const double price =
                        round2(std::exp(o + w[m] - (static_cast<double>(m) / kSteps) * (w[kSteps] - r)));
                    hi = std::max(hi, price);
                    lo = std::min(lo, price);
                }
                const double activity = std::pow(sk, 1.5) * std::exp(0.35 * rng.normal()) *
                                        (1.0 + 1.5 * std::fabs(r) / std::max(bar_sd, 1e-12));
                const double vol = std::max(100.0, std::floor(a.base_volume * activity / 100.0) * 100.0);
                if (!halted) {
                    mk.rows.push_back({ts, a.ticker, po, hi, lo, pc, vol, d, k});
                }
                idio[i].update(e, regime[i] == 1 ? kAgitatedMult : 1.0);
            }
            mkt.update(f, stress ? kStressOmegaMult : 1.0);
            for (int j = 0; j < kSectors; ++j)
                sect[j].update(g[j]);
        }
    }
    mk.events.push_back({kStressEnd + 1, timestamp(days[kStressEnd + 1], kOpenMinute),
                         "market volatility regime back to normal"});

    // Preserve this annotation in scenario.csv for historical comparability.
    mk.events.push_back(
        {60, timestamp(days[60], kOpenMinute), "option book set up (options.csv); expiry 2026-11-20"});
    degrade(mk, days);
    std::sort(mk.events.begin(), mk.events.end(),
              [](const ScenarioEvent& a, const ScenarioEvent& b) { return a.timestamp < b.timestamp; });

    record_parameters(mk, mkt, sect, idio, bend);
    return mk;
}

FILE* open_out(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        throw std::runtime_error("cannot write " + path);
    return f;
}

void write_market(const SyntheticMarket& m, const std::string& dir) {
    std::filesystem::create_directories(dir);
    FILE* f = open_out(dir + "/assets.csv");
    std::fprintf(f, "ticker,name,sector,market_beta\n");
    for (const auto& a : kAssets)
        std::fprintf(f, "%s,%s,%s,%.2f\n", a.ticker, a.name, a.sector, a.beta);
    std::fclose(f);
    auto write_prices = [&](const std::string& path, const std::vector<BarRow>& rows) {
        FILE* p = open_out(path);
        std::fprintf(p, "timestamp,ticker,open,high,low,close,volume\n");
        for (const BarRow& r : rows)
            std::fprintf(p, "%s,%s,%.2f,%.2f,%.2f,%.2f,%.0f\n", r.time.c_str(), r.ticker.c_str(), r.open,
                         r.high, r.low, r.close, r.volume);
        std::fclose(p);
    };
    write_prices(dir + "/prices_15m.csv", m.rows);
    if (!m.degraded_rows.empty())
        write_prices(dir + "/prices_15m_degraded.csv", m.degraded_rows);

    f = open_out(dir + "/scenario.csv");
    std::fprintf(f, "day,timestamp,event\n");
    for (const ScenarioEvent& e : m.events)
        std::fprintf(f, "%d,%s,\"%s\"\n", e.day, e.timestamp.c_str(), e.text.c_str());
    std::fclose(f);

    f = open_out(dir + "/simulation_truth.csv");
    for (const std::string& line : m.truth_lines)
        std::fprintf(f, "%s\n", line.c_str());
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3 || std::string(argv[1]) != "--out") {
        std::fprintf(stderr, "Usage: generate_synthetic --out DIR\n");
        return 2;
    }
    try {
        const auto market = generate_market();
        write_market(market, argv[2]);
        std::printf("Wrote %zu clean and %zu degraded bars to %s\n", market.rows.size(),
                    market.degraded_rows.size(), argv[2]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
