#include "rcaviar/shared_data.hpp"
#include "garcht/math.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <stdexcept>

namespace rcaviar {
using garcht::JumpFilterConfig;
std::vector<Window> make_bar_windows(const garcht::BarPanel& panel, std::size_t asset,
                                     const garcht::BarPanel* printed, const std::vector<double>* view_returns) {
    if (asset>=panel.num_assets()) throw std::invalid_argument("asset index out of range");
    const auto session=garcht::detect_session(printed?*printed:panel);
    if (session.bar_minutes!=15) throw std::invalid_argument("shared-data mode requires 15-minute bars");
    std::vector<double> returns, printed_returns;
    std::vector<int> slots;
    garcht::bar_returns(panel,session,returns,slots);
    if (view_returns) returns=*view_returns;
    if (printed) garcht::bar_returns(*printed,session,printed_returns,slots);
    const std::size_t n=panel.num_assets();
    auto price=[&](const std::vector<double>& m,std::size_t i) { const double p=panel.at(m,i,asset); return std::isfinite(p) && p>0 ? p : std::nan(""); };
    auto valid_close=[&](std::size_t i) { return std::isfinite(price(panel.close,i)); };
    std::vector<Window> windows;
    for (std::size_t i=0; i<panel.num_bars(); ++i) {
        const int s=slots[i];
        if (s<3 || s>=session.bars_per_day-1 || !valid_close(i)) continue;
        // The hour before the forecast: the price at its start (close of slot s-4, or the session
        // open for s = 3) and the closes of slots s-3 .. s of the same session.
        std::array<std::size_t,5> at; at.fill(panel.num_bars());  // panel row of slots s-4 .. s
        for (std::size_t j=i+1; j-- > 0;) {
            if (panel.date[j]!=panel.date[i]) break;
            if (slots[j]>=s-4 && slots[j]<=s) at[static_cast<std::size_t>(slots[j]-(s-4))]=j;
            if (slots[j]>=0 && slots[j]<s-4) break;
        }
        auto have=[&](std::size_t k) { return at[k]<panel.num_bars(); };
        const double start=s==3 ? (have(1) ? price(panel.open,at[1]) : std::nan(""))
                                : (have(0) ? price(panel.close,at[0]) : std::nan(""));
        if (!std::isfinite(start)) continue;
        // R and RV from the returns between consecutive available prices. Their squares add up to an
        // coarser realized variance when a missing interior price merges two returns. R is exact
        // whenever the prices at the start and end are known. Up to
        // two of the four closes may be missing (a two-bar halt after a shock still reaches the
        // features); a window with three missing closes is dropped.
        int missing=0;
        double aggregate=0,rv=0,prev=start;
        bool prev_is_last=true;  // the previous available price is the one just before (no merge)
        for (std::size_t k=1; k<=4; ++k) {
            const double c=have(k) ? price(panel.close,at[k]) : std::nan("");
            if (!std::isfinite(c)) { ++missing; prev_is_last=false; continue; }
            // the engines' single-bar return when nothing is missing in between (bit-identical
            // features on complete data), the log-ratio across a missing price otherwise
            const double r=prev_is_last ? returns[at[k]*n+asset] : std::log(c/prev);
            aggregate+=r; rv+=r*r;
            prev=c; prev_is_last=true;
        }
        if (missing>2 || !std::isfinite(aggregate) || !std::isfinite(rv)) continue;
        // Forecast existence depends on observed features, never future data.
        // A missing next bar has an unscorable target but still updates q.
        const bool next_bar=i+1<panel.num_bars() && panel.date[i+1]==panel.date[i] && slots[i+1]==slots[i]+1
            && panel.time_key[i+1]-panel.time_key[i]==900000;
        double target=std::nan("");
        if (next_bar && valid_close(i+1)) target=returns[(i+1)*n+asset];
        Window w{panel.time_key[i]/1000,panel.time_key[i]/1000+900,{aggregate,rv,target}};
        if (printed) {  // the same target as printed: what the forecast is scored on
            const double c=printed->at(printed->close,i+1<panel.num_bars()?i+1:i,asset);
            w.scored_return=next_bar && std::isfinite(c) && c>0 ? printed_returns[(i+1)*n+asset] : std::nan("");
        }
        windows.push_back(w);
    }
    return windows;
}
namespace {
constexpr int bar_seconds=900;
bool valid_price(double price) { return std::isfinite(price) && price>0; }
double log_return(double from,double to) {
    return valid_price(from) && valid_price(to) ? std::log(to/from) : std::nan("");
}
struct TradingBar {
    std::int64_t close_time=0, confirmed_at=0;
    int slot=0;
    double open=0, checked=0, printed=0;
    bool held=false;
};

void build_full_session(SharedData& data,const garcht::BarPanel& raw,const garcht::BarPanel& panel,
                        std::size_t asset,const garcht::SessionSpec& session,const std::vector<int>& dates,
                        const std::vector<std::int64_t>& confirmations,const std::vector<char>& held) {
    std::vector<TradingBar> grid;
    std::size_t row=0;
    const double missing=std::nan("");
    for (const int date:dates) {
        const auto open=garcht::TimePoint{date,session.open_minute,0}.key()/1000;
        data.session_starts.push_back(open);
        for (int slot=0;slot<session.bars_per_day;++slot) {
            const auto close=open+bar_seconds*(slot+1);
            while (row<raw.num_bars() && raw.time_key[row]<close*1000) ++row;
            TradingBar bar{close,0,slot,missing,missing,missing,false};
            if (row<raw.num_bars() && raw.time_key[row]==close*1000) {
                bar.open=raw.at(raw.open,row,asset);
                bar.checked=panel.at(panel.close,row,asset);
                bar.printed=raw.at(raw.close,row,asset);
                bar.confirmed_at=confirmations[row];
                bar.held=held[row];
            }
            grid.push_back(bar);
        }
    }
    // A close-to-open jump is never an input or a target for these trading-bar forecasts.
    for (std::size_t i=0;i<grid.size();++i) {
        const auto& bar=grid[i];
        const auto issue=bar.close_time-bar_seconds;
        const double checked=log_return(bar.slot==0 ? bar.open : grid[i-1].checked,bar.checked);
        const double printed=log_return(bar.slot==0 ? bar.open : grid[i-1].printed,bar.printed);
        data.return_times.push_back(bar.close_time);
        data.returns.push_back(checked);
        data.return_slots.push_back(bar.slot);
        data.return_confirmations.push_back(bar.confirmed_at);
        const auto confirmation=bar.slot==0 ? 0 : grid[i-1].confirmed_at;
        const bool held_price=bar.slot!=0 && grid[i-1].held;
        Window w{issue,bar.close_time,{missing,missing,checked},printed,!held_price,bar.slot,confirmation,held_price};
        const auto available_at=std::max(issue,confirmation);
        const auto close_as_of=[&](std::size_t j) {
            return grid[j].confirmed_at<=available_at ? grid[j].checked : missing;
        };
        if (i>=4 && (!held_price || confirmation>0)) {
            double aggregate=0,rv=0;
            int gaps=0;
            bool valid=true;
            std::size_t begin=i-4;
            while (begin<i) {
                // Merge missing closes only within a session and only with observed endpoints.
                std::size_t end=begin+1;
                while (end<i && grid[end].slot!=0) ++end;
                double previous=grid[begin].slot==0 ? grid[begin].open : close_as_of(begin-1);
                if (!valid_price(previous) || !valid_price(close_as_of(end-1))) {
                    valid=false;
                    break;
                }
                for (auto j=begin;j<end;++j) {
                    const double close=close_as_of(j);
                    if (!valid_price(close)) { ++gaps; continue; }
                    const double r=log_return(previous,close);
                    aggregate+=r; rv+=r*r;
                    previous=close;
                }
                begin=end;
            }
            if (valid && gaps<=2) {
                w.observation.aggregate_return=aggregate;
                w.observation.realized_variance=rv;
            }
        }
        data.windows.push_back(w);
    }
}
}

SharedData read_shared_data(const std::string& folder, const std::string& ticker, int window_days, const std::string& prices_path,
                            bool jump_filter,bool session_only) {
    if (window_days<0) throw std::invalid_argument("window-days must be positive");
    const auto csv=garcht::read_csv((std::filesystem::path(folder)/"assets.csv").string());
    const int column=csv.column("ticker");
    if (column<0) throw std::invalid_argument("assets.csv needs ticker column");
    auto upper=[](std::string s) { for (char& c:s) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; };
    std::vector<std::string> tickers;
    for (const auto& row:csv.rows) {
        if (static_cast<std::size_t>(column)>=row.size()) throw std::invalid_argument("incomplete asset row");
        tickers.push_back(upper(row[static_cast<std::size_t>(column)]));
    }
    const auto found=std::find(tickers.begin(),tickers.end(),upper(ticker));
    if (found==tickers.end()) throw std::invalid_argument("ticker absent from assets.csv: "+ticker);
    const auto asset=static_cast<std::size_t>(found-tickers.begin());
    const auto base_path=(std::filesystem::path(folder)/"prices_15m.csv").string();
    const auto raw=garcht::load_bars_csv(prices_path.empty()?base_path:prices_path,tickers,-180,nullptr,session_only);
    const auto session=session_only ? garcht::detect_session(raw) : garcht::SessionSpec{};
    // Alternate feeds share the reference archive's session dates. Corruption cannot move the grid.
    const auto reference_dates=(!session_only && !prices_path.empty())
        ? garcht::load_bars_csv(base_path,tickers).date : raw.date;
    // the models' view: the jump filter decides every stock's bars in time order (causal). A bad tick
    // never enters. A held print that the next bar confirms is genuine: it is put back at its own bar,
    // so the features and the baselines' returns are those of the prices as printed, but the window
    // of that bar becomes a catch-up window (emit=false): the CAViaR recursion takes its update when
    // the confirmation arrives, before the next bar's, and no forecast is issued at the held bar. A
    // recursion fed one update less would carry the shock one step less than the unprotected model.
    garcht::BarPanel panel=raw;
    std::vector<double> returns; std::vector<int> slots;
    garcht::JumpFilter filter(raw.num_assets(),session);
    std::vector<std::int64_t> confirmations(panel.num_bars(),0);
    std::vector<char> held_prices(panel.num_bars(),0);
    if (jump_filter) {
        for (std::size_t t=0;t<panel.num_bars();++t) {
            filter.apply(panel,t);
            if (t+1==panel.num_bars() || panel.date[t+1]!=panel.date[t]) filter.end_session();
        }
        std::vector<std::size_t> held(panel.num_assets(),panel.num_bars());  // last held bar per stock
        for (const auto& e:filter.events()) {
            if (e.action=="HELD") {
                held[e.asset]=e.bar;
                if (e.asset==asset) held_prices[e.bar]=1;
            }
            else if (e.action=="SHOCK_ACCEPTED" && held[e.asset]<panel.num_bars()) {
                const std::size_t k=held[e.asset]*panel.num_assets()+e.asset;
                panel.close[k]=raw.close[k];  // the genuine print, back at its bar
                if (e.asset==asset) confirmations[held[e.asset]]=panel.time_key[e.bar]/1000;
                held[e.asset]=panel.num_bars();
            }
        }
    }
    garcht::bar_returns(panel,session,returns,slots);
    std::vector<int> dates;
    for (int date:reference_dates) if (dates.empty() || date!=dates.back()) dates.push_back(date);
    // default: 40 sessions, the same window in every engine (half of the sessions if fewer)
    const auto days=window_days==0?(dates.size()>40?std::size_t{40}:std::max<std::size_t>(5,dates.size()/2)):static_cast<std::size_t>(window_days);
    if (days==0 || days>=dates.size()) throw std::invalid_argument("training window must leave out-of-sample sessions");
    std::int64_t cutoff=garcht::TimePoint{dates[days-1],session.open_minute+session.bar_minutes*session.bars_per_day,0}.key()/1000;
    if (session_only) {
        for (std::size_t i=0;i<panel.num_bars();++i) if (panel.date[i]==dates[days-1]) cutoff=panel.time_key[i]/1000;
    }
    SharedData result{};
    result.cutoff=cutoff; result.sessions=dates.size(); result.training_sessions=days;
    result.bad_rows=raw.bad_rows; result.duplicates=raw.duplicates;
    result.bars_per_day=session.bars_per_day;
    if (jump_filter) {
        const auto c=filter.counts();
        result.jump_events=filter.events();
        result.protection="jump filter (z "+std::to_string(static_cast<int>(JumpFilterConfig{}.z))+", every stock): isolated jumps held "
            +std::to_string(c.held)+" (bad ticks removed "+std::to_string(c.bad_ticks)+", genuine moves accepted one bar late "
            +std::to_string(c.accepted)+", held at a session's last bar "+std::to_string(c.undecided)+"), market moves kept "
            +std::to_string(c.market_moves);
    } else {
        result.protection="data protection: none";
    }
    if (!session_only) {
        build_full_session(result,raw,panel,asset,session,dates,confirmations,held_prices);
        return result;
    }
    result.windows=make_bar_windows(panel,asset,jump_filter?&raw:nullptr,&returns);
    if (result.windows.empty()) throw std::invalid_argument("no complete intraday windows for ticker");
    for (auto& w:result.windows) {
        const auto it=std::lower_bound(panel.time_key.begin(),panel.time_key.end(),w.forecast_time*1000);
        if (it!=panel.time_key.end() && *it==w.forecast_time*1000)
            w.emit=confirmations[static_cast<std::size_t>(it-panel.time_key.begin())]==0;
    }
    for (std::size_t i=0;i<panel.num_bars();++i) {
        const auto time=panel.time_key[i]/1000;
        if (i==0 || panel.date[i]!=panel.date[i-1]) result.session_starts.push_back(time);
        else for (auto missing=panel.time_key[i-1]/1000+900;missing<time;missing+=900) {
            result.return_times.push_back(missing); result.returns.push_back(std::nan(""));
            result.return_slots.push_back(slots[i-1]<0?-1:slots[i-1]+static_cast<int>((missing-panel.time_key[i-1]/1000)/900));
        }
        double r=returns[i*panel.num_assets()+asset];
        // A return spanning an absent close is not a single-bar observation.
        if (slots[i]<0 || (slots[i]>0 && (i==0 || panel.date[i-1]!=panel.date[i] || slots[i-1]+1!=slots[i]
            || !std::isfinite(panel.at(panel.close,i-1,asset))))) r=std::nan("");
        result.return_times.push_back(time); result.returns.push_back(r); result.return_slots.push_back(slots[i]);
    }
    return result;
}
garcht::CoverageTest coverage_with_boundaries(const std::vector<int>& hits,
                                            const std::vector<bool>& adjacent, double tau) {
    if (hits.size()!=adjacent.size() || !std::isfinite(tau) || tau<=0 || tau>=1)
        throw std::invalid_argument("invalid coverage inputs");
    auto result=garcht::coverage_test(hits,tau);
    double counts[2][2]{};
    for (std::size_t i=1;i<hits.size();++i) if (adjacent[i]) ++counts[hits[i-1]!=0][hits[i]!=0];
    const double n0=counts[0][0]+counts[0][1], n1=counts[1][0]+counts[1][1];
    if (n0+n1==0) { result.lr_ind=result.p_ind=result.lr_cc=result.p_cc=std::nan(""); return result; }
    const double p0=n0>0?counts[0][1]/n0:0, p1=n1>0?counts[1][1]/n1:0;
    const double p=(counts[0][1]+counts[1][1])/(n0+n1);
    auto xlog=[](double n,double probability) { return n==0?0:n*std::log(probability); };
    const double null=xlog(counts[0][0]+counts[1][0],1-p)+xlog(counts[0][1]+counts[1][1],p);
    const double alternate=xlog(counts[0][0],1-p0)+xlog(counts[0][1],p0)+xlog(counts[1][0],1-p1)+xlog(counts[1][1],p1);
    result.lr_ind=std::max(0.0,2*(alternate-null));
    result.p_ind=garcht::math::chi2_sf(result.lr_ind,1);
    result.lr_cc=result.lr_uc+result.lr_ind;
    result.p_cc=garcht::math::chi2_sf(result.lr_cc,2);
    return result;
}
}
