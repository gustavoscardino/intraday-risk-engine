#include "high_frequency.hpp"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace {
int checks=0;
void require(bool condition, const char* message) { ++checks; if (!condition) throw std::runtime_error(message); }
void close(double actual, double expected, double tolerance=1e-12) { require(std::abs(actual-expected)<=tolerance,"numeric mismatch"); }
template<class F> void rejects(F fn) { bool rejected=false; try { fn(); } catch (const std::exception&) { rejected=true; } require(rejected,"invalid input accepted"); }
}
int main() {
    try {
        std::vector<rcaviar::Price> prices;
        for (int i=0;i<=240;++i) prices.push_back({5*i,100*std::exp(.0001*i)});
        const auto windows=rcaviar::make_windows(prices);
        require(windows.size()==16,"pending forecasts must be emitted without future prices");
        require(std::isnan(windows.back().observation.target_return),"pending forecast must have no target");
        rcaviar::StreamingWindows streaming;
        std::size_t emitted=0;
        for (const auto& price:prices) if (const auto w=streaming.push(price)) {
            close(w->observation.aggregate_return,windows[emitted].observation.aggregate_return);
            close(w->observation.realized_variance,windows[emitted].observation.realized_variance);
            require(w->forecast_time==windows[emitted++].forecast_time,"stream/replay cadence differs");
            require(std::isnan(w->observation.target_return),"stream sees future labels");
        }
        require(emitted==windows.size(),"stream/replay count differs");
        auto gapped=prices;
        for (std::size_t i=120;i<gapped.size();++i) gapped[i].timestamp+=3600;
        rejects([&]{rcaviar::make_windows(gapped);});
        const auto reset=rcaviar::make_windows(gapped,true);
        require(reset.size()==11,"session gap must restart feature warmup");
        require(std::isnan(reset.front().observation.target_return),"target must not cross session gap");
        close(windows[0].observation.aggregate_return,.006);
        close(windows[0].observation.realized_variance,60e-8);
        close(windows[0].observation.target_return,.006);
        require(windows[0].forecast_time==300 && windows[0].target_time==600,"target timing");
        require(windows[1].forecast_time-windows[0].forecast_time==60,"update cadence");
        require(windows[5].forecast_time==windows[0].target_time,"non-overlapping evaluation");
        auto future_changed=prices; future_changed[70].price*=2;
        const auto changed=rcaviar::make_windows(future_changed);
        close(changed[0].observation.aggregate_return,windows[0].observation.aggregate_return);
        close(changed[0].observation.realized_variance,windows[0].observation.realized_variance);
        auto bad=prices; bad[1].timestamp=0; rejects([&]{rcaviar::make_windows(bad);});
        bad=prices; bad[1].timestamp=6; rejects([&]{rcaviar::make_windows(bad);});
        bad=prices; bad[1].price=0; rejects([&]{rcaviar::make_windows(bad);});
        // Valid extreme returns are retained, including their RV contribution.
        require(changed[1].observation.realized_variance>.5,"extreme return discarded");
        std::cout << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
