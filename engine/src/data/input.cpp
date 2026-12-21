#include "risk/input.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <stdexcept>

namespace risk {

std::vector<Window> make_bar_windows(const BarPanel& panel, std::size_t asset, const BarPanel* printed,
                                     const std::vector<double>* view_returns) {
    if (asset >= panel.num_assets())
        throw std::invalid_argument("asset index out of range");
    const auto session = detect_session(printed ? *printed : panel);
    if (session.bar_minutes != 15)
        throw std::invalid_argument("shared-data mode requires 15-minute bars");
    std::vector<double> computed, printed_returns;
    std::vector<int> slots;
    if (!view_returns)
        bar_returns(panel, session, computed, slots);
    if (printed)
        bar_returns(*printed, session, printed_returns, slots);
    else if (view_returns)
        for (int minute : panel.minute)
            slots.push_back(bar_slot(minute, session));
    const auto& returns = view_returns ? *view_returns : computed;
    auto price = [&](const std::vector<double>& m, std::size_t i) {
        const double p = panel.at(m, i, asset);
        return std::isfinite(p) && p > 0 ? p : std::nan("");
    };
    auto valid_close = [&](std::size_t i) { return std::isfinite(price(panel.close, i)); };
    std::vector<Window> windows;
    for (std::size_t i = 0; i < panel.num_bars(); ++i) {
        const int s = slots[i];
        if (s < 3 || s >= session.bars_per_day - 1 || !valid_close(i))
            continue;
        // The hour before the forecast: the price at its start (close of slot s-4, or the session
        // open for s = 3) and the closes of slots s-3 .. s of the same session.
        std::array<std::size_t, 5> at;
        at.fill(panel.num_bars());  // panel row of slots s-4 .. s
        for (std::size_t j = i + 1; j-- > 0;) {
            if (panel.date[j] != panel.date[i])
                break;
            if (slots[j] >= s - 4 && slots[j] <= s)
                at[static_cast<std::size_t>(slots[j] - (s - 4))] = j;
            if (slots[j] >= 0 && slots[j] < s - 4)
                break;
        }
        auto have = [&](std::size_t k) { return at[k] < panel.num_bars(); };
        const double start = s == 3 ? (have(1) ? price(panel.open, at[1]) : std::nan(""))
                                    : (have(0) ? price(panel.close, at[0]) : std::nan(""));
        if (!std::isfinite(start))
            continue;
        // R and RV from the returns between consecutive available prices. Their squares add up to a
        // coarser realized variance when a missing interior price merges two returns. R is exact
        // whenever the prices at the start and end are known. Up to
        // two of the four closes may be missing (a two-bar halt after a shock still reaches the
        // features); a window with three missing closes is dropped.
        Window w{};
        int first_slot = s - 3;
        int missing = 0;
        double aggregate = 0, rv = 0, prev = start;
        bool prev_is_last = true;  // the previous available price is the one just before (no merge)
        for (std::size_t k = 1; k <= 4; ++k) {
            const double c = have(k) ? price(panel.close, at[k]) : std::nan("");
            if (!std::isfinite(c)) {
                ++missing;
                prev_is_last = false;
                continue;
            }
            // Reuse the stored return for consecutive closes. Across a gap,
            // measure one return between the two available prices.
            const double r = prev_is_last ? panel.at(returns, at[k], asset) : std::log(c / prev);
            w.segments[w.segment_count++] = {r, first_slot, slots[at[k]]};
            first_slot = slots[at[k]] + 1;
            aggregate += r;
            rv += r * r;
            prev = c;
            prev_is_last = true;
        }
        if (missing > 2 || !std::isfinite(aggregate) || !std::isfinite(rv))
            continue;
        // Forecast existence depends on observed features, never future data.
        // A missing next bar has an unscorable target but still updates q.
        const bool next_bar = i + 1 < panel.num_bars() && panel.date[i + 1] == panel.date[i] &&
                              slots[i + 1] == slots[i] + 1 &&
                              panel.time_key[i + 1] - panel.time_key[i] == bar_seconds * 1000;
        double target = std::nan("");
        if (next_bar && valid_close(i + 1))
            target = panel.at(returns, i + 1, asset);
        w.forecast_time = panel.time_key[i] / 1000;
        w.target_time = w.forecast_time + bar_seconds;
        w.observation = {aggregate, rv, target};
        if (printed) {  // the same target as printed: what the forecast is scored on
            const double c = printed->at(printed->close, i + 1 < panel.num_bars() ? i + 1 : i, asset);
            w.scored_return = next_bar && std::isfinite(c) && c > 0
                                  ? printed->at(printed_returns, i + 1, asset)
                                  : std::nan("");
        }
        windows.push_back(w);
    }
    return windows;
}

namespace {

bool valid_price(double price) {
    return std::isfinite(price) && price > 0;
}

double log_return(double from, double to) {
    return valid_price(from) && valid_price(to) ? std::log(to / from) : std::nan("");
}

struct TradingBar {
    std::int64_t close_time = 0, confirmed_at = 0;
    int slot = 0;
    double open = 0, checked = 0, printed = 0;
    bool held = false;
};

void build_full_session(ReplayInput& data, const BarPanel& raw, const BarPanel& panel, std::size_t asset,
                        const SessionSpec& session, const std::vector<int>& dates,
                        const std::vector<std::int64_t>& confirmations, const std::vector<char>& held) {
    // Keep a slot for each scheduled bar so a missing row cannot shift later targets.
    std::vector<TradingBar> grid;
    std::size_t row = static_cast<std::size_t>(
        std::lower_bound(raw.date.begin(), raw.date.end(), dates.front()) - raw.date.begin());
    const double missing = std::nan("");
    for (const int date : dates) {
        const auto open = TimePoint{date, session.open_minute, 0}.key() / 1000;
        data.session_starts.push_back(open);
        for (int slot = 0; slot < session.bars_per_day; ++slot) {
            const auto close = open + bar_seconds * (slot + 1);
            while (row < raw.num_bars() && raw.time_key[row] < close * 1000)
                ++row;
            TradingBar bar{close, 0, slot, missing, missing, missing, false};
            if (row < raw.num_bars() && raw.time_key[row] == close * 1000) {
                bar.open = raw.at(raw.open, row, asset);
                bar.checked = panel.at(panel.close, row, asset);
                bar.printed = raw.at(raw.close, row, asset);
                bar.confirmed_at = confirmations[row];
                bar.held = held[row];
            }
            grid.push_back(bar);
        }
    }

    // Use the opening price for the first return of each session. The checked
    // series drives model updates and the printed series determines realized losses.
    for (std::size_t i = 0; i < grid.size(); ++i) {
        const auto& bar = grid[i];
        const auto issue = bar.close_time - bar_seconds;
        const double checked = log_return(bar.slot == 0 ? bar.open : grid[i - 1].checked, bar.checked);
        const double printed = log_return(bar.slot == 0 ? bar.open : grid[i - 1].printed, bar.printed);
        data.return_times.push_back(bar.close_time);
        data.returns.push_back(checked);
        data.return_slots.push_back(bar.slot);
        data.return_confirmations.push_back(bar.confirmed_at);
        const auto confirmation = bar.slot == 0 ? 0 : grid[i - 1].confirmed_at;
        const bool held_price = bar.slot != 0 && grid[i - 1].held;
        Window w{issue,        bar.close_time, {missing, missing, checked},
                 printed,      !held_price,    bar.slot,
                 confirmation, held_price};
        const auto available_at = std::max(issue, confirmation);
        const auto close_as_of = [&](std::size_t j) {
            return grid[j].confirmed_at <= available_at ? grid[j].checked : missing;
        };
        if (i >= 4 && (!held_price || confirmation > 0)) {
            double aggregate = 0, rv = 0;
            int gaps = 0;
            bool valid = true;
            std::size_t begin = i - 4;
            while (begin < i) {
                // Merge missing closes only within a session and only with observed endpoints.
                std::size_t end = begin + 1;
                while (end < i && grid[end].slot != 0)
                    ++end;
                double previous = grid[begin].slot == 0 ? grid[begin].open : close_as_of(begin - 1);
                if (!valid_price(previous) || !valid_price(close_as_of(end - 1))) {
                    valid = false;
                    break;
                }
                int first_slot = grid[begin].slot;
                for (auto j = begin; j < end; ++j) {
                    const double close = close_as_of(j);
                    if (!valid_price(close)) {
                        ++gaps;
                        continue;
                    }
                    const double r = log_return(previous, close);
                    w.segments[w.segment_count++] = {r, first_slot, grid[j].slot};
                    first_slot = grid[j].slot + 1;
                    aggregate += r;
                    rv += r * r;
                    previous = close;
                }
                begin = end;
            }
            if (valid && gaps <= 2) {
                w.observation.aggregate_return = aggregate;
                w.observation.realized_variance = rv;
            }
        }
        data.windows.push_back(w);
    }
}

// A checkpoint contains only earlier sessions. Each view replays this session
// in market order, so late rows can change a cross-stock jump decision too.
void screen_session(BarPanel& panel, const BarPanel& raw, JumpFilter& filter,
                    const SessionSpec& session, std::size_t start, std::size_t end,
                    std::size_t asset, std::vector<std::int64_t>& confirmations,
                    std::vector<char>& held_prices) {
    const auto first = filter.events().size();
    for (auto t = start; t < end; ++t)
        filter.apply(t, panel.timestamps[t], panel.date[t], bar_slot(panel.minute[t], session),
                     panel.row_data(panel.open, t), panel.row_data(panel.close, t));
    std::vector<std::size_t> held(panel.num_assets(), panel.num_bars());
    for (auto i = first; i < filter.events().size(); ++i) {
        const auto& e = filter.events()[i];
        if (e.action == "HELD") {
            held[e.asset] = e.bar;
            if (e.asset == asset)
                held_prices[e.bar] = 1;
        } else if (e.action == "SHOCK_ACCEPTED" && held[e.asset] < panel.num_bars()) {
            const auto bar = held[e.asset];
            panel.at(panel.close, bar, e.asset) = raw.at(raw.close, bar, e.asset);
            if (e.asset == asset)
                confirmations[bar] = panel.time_key[e.bar] / 1000;
            held[e.asset] = panel.num_bars();
        }
    }
}

void arrival_views(std::map<std::int64_t, ArrivalView>& views, const BarPanel& raw,
                   const BarPanel& panel, std::size_t start, std::size_t end, std::size_t asset,
                   const SessionSpec& session, const JumpFilter& opening, bool screen,
                   const std::vector<std::int64_t>& confirmations, const std::vector<char>& held,
                   const std::vector<int>& reference_dates) {
    const int date = raw.date[start];
    const auto open = TimePoint{date, session.open_minute, 0}.key() / 1000;
    std::map<std::int64_t, std::vector<std::size_t>> outstanding;
    for (auto t = start; t < end; ++t) {
        const int slot = bar_slot(raw.minute[t], session);
        if (slot < 0)
            continue;
        for (auto cell = raw.cell_index(t, 0); cell < raw.cell_index(t + 1, 0); ++cell)
            for (auto issue = open + (slot + 1) * bar_seconds;
                 issue * 1000 < raw.arrival[cell] && issue < open + session.bars_per_day * bar_seconds;
                 issue += bar_seconds)
                outstanding[issue].push_back(cell);
    }
    if (outstanding.empty())
        return;
    // The first four windows may also need the preceding session's prices.
    std::vector<int> dates;
    const auto day = std::lower_bound(reference_dates.begin(), reference_dates.end(), date);
    if (day != reference_dates.begin())
        dates.push_back(*(day - 1));
    dates.push_back(date);
    BarPanel visible = panel;
    for (const auto& [issue, missing] : outstanding) {
        const auto first = raw.cell_index(start, 0), last = raw.cell_index(end, 0);
        std::copy(raw.open.begin() + first, raw.open.begin() + last, visible.open.begin() + first);
        std::copy(raw.close.begin() + first, raw.close.begin() + last, visible.close.begin() + first);
        for (auto cell : missing)
            visible.open[cell] = visible.close[cell] = std::nan("");
        auto confirmed = confirmations;
        auto hidden = held;
        if (screen) {
            auto filter = opening;
            const auto stop = std::upper_bound(raw.time_key.begin() + start,
                                               raw.time_key.begin() + end, issue * 1000);
            screen_session(visible, raw, filter, session, start, stop - raw.time_key.begin(),
                           asset, confirmed, hidden);
        }
        ReplayInput prefix;
        build_full_session(prefix, raw, visible, asset, session, dates, confirmed, hidden);
        const auto offset = (dates.size() - 1) * session.bars_per_day;
        const auto n = (issue - open) / bar_seconds;
        auto& view = views[issue];
        view.windows.assign(prefix.windows.begin() + offset, prefix.windows.begin() + offset + n + 1);
        view.returns.assign(prefix.returns.begin() + offset, prefix.returns.begin() + offset + n);
        view.confirmations.assign(prefix.return_confirmations.begin() + offset,
                                  prefix.return_confirmations.begin() + offset + n);
    }
}
}  // namespace

ReplayInput load_replay_input(const std::string& folder, const std::string& ticker, int window_days,
                              const std::string& prices_path, bool jump_filter, bool session_only) {
    if (window_days < 0)
        throw std::invalid_argument("window-days must be positive");
    const auto csv = read_csv((std::filesystem::path(folder) / "assets.csv").string());
    const int column = csv.column("ticker");
    if (column < 0)
        throw std::invalid_argument("assets.csv needs ticker column");
    auto upper = [](std::string s) {
        for (char& c : s)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return s;
    };
    std::vector<std::string> tickers;
    for (const auto& row : csv.rows) {
        if (static_cast<std::size_t>(column) >= row.size())
            throw std::invalid_argument("incomplete asset row");
        tickers.push_back(upper(row[static_cast<std::size_t>(column)]));
    }
    const auto found = std::find(tickers.begin(), tickers.end(), upper(ticker));
    if (found == tickers.end())
        throw std::invalid_argument("ticker absent from assets.csv: " + ticker);
    const auto asset = static_cast<std::size_t>(found - tickers.begin());
    const auto base_path = (std::filesystem::path(folder) / "prices_15m.csv").string();
    const auto raw =
        load_bars_csv(prices_path.empty() ? base_path : prices_path, tickers, -180, session_only);
    const auto session = session_only ? detect_session(raw) : SessionSpec{};
    // Alternate feeds share the reference archive's session dates. Corruption cannot move the grid.
    const auto reference_dates =
        (!session_only && !prices_path.empty()) ? load_bars_csv(base_path, tickers).date : raw.date;
    // A confirmed jump belongs to its original bar, but it becomes observable
    // only at confirmation. Track both times so replay can update the model
    // without issuing a forecast while the price was on hold.
    BarPanel panel = raw;
    JumpFilter filter(panel.tickers, session.bars_per_day);
    std::vector<std::int64_t> confirmations(panel.num_bars(), 0);
    std::vector<char> held_prices(panel.num_bars(), 0);
    if (session_only && !raw.arrival.empty())
        throw std::invalid_argument("arrival timestamps require the scheduled replay");
    std::map<std::int64_t, ArrivalView> views;
    for (std::size_t start = 0; start < raw.num_bars();) {
        std::size_t end = start + 1;
        while (end < raw.num_bars() && raw.date[end] == raw.date[start])
            ++end;
        if (!raw.arrival.empty())
            arrival_views(views, raw, panel, start, end, asset, session, filter, jump_filter,
                          confirmations, held_prices, reference_dates);
        if (jump_filter) {
            screen_session(panel, raw, filter, session, start, end, asset, confirmations, held_prices);
            filter.end_session();
        }
        start = end;
    }
    std::vector<int> dates;
    for (int date : reference_dates)
        if (dates.empty() || date != dates.back())
            dates.push_back(date);

    // Reserve 40 sessions for training when possible. On shorter histories,
    // use half the sessions with a minimum of five.
    const auto days = window_days == 0 ? (dates.size() > 40 ? std::size_t{40}
                                                            : std::max<std::size_t>(5, dates.size() / 2))
                                       : static_cast<std::size_t>(window_days);
    if (days == 0 || days >= dates.size())
        throw std::invalid_argument("training window must leave out-of-sample sessions");
    std::int64_t cutoff =
        TimePoint{dates[days - 1], session.open_minute + session.bar_minutes * session.bars_per_day, 0}
            .key() /
        1000;
    if (session_only) {
        for (std::size_t i = 0; i < panel.num_bars(); ++i)
            if (panel.date[i] == dates[days - 1])
                cutoff = panel.time_key[i] / 1000;
    }
    ReplayInput result{};
    result.arrival_views = std::move(views);
    result.cutoff = cutoff;
    result.sessions = dates.size();
    result.training_sessions = days;
    result.bad_rows = raw.bad_rows;
    result.duplicates = raw.duplicates;
    result.bars_per_day = session.bars_per_day;
    if (jump_filter) {
        const auto c = filter.counts();
        result.jump_events = filter.events();
        result.protection = "jump filter (z " + std::to_string(static_cast<int>(JumpFilterConfig{}.z)) +
                            ", every stock): isolated jumps held " + std::to_string(c.held) +
                            " (bad ticks removed " + std::to_string(c.bad_ticks) +
                            ", genuine moves accepted one bar late " + std::to_string(c.accepted) +
                            ", held at a session's last bar " + std::to_string(c.undecided) +
                            "), market moves kept " + std::to_string(c.market_moves);
    } else {
        result.protection = "data protection: none";
    }
    result.description =
        std::string(session_only ? "Shared 15m bars; preceding 1h features"
                                 : "Shared 15m bars; last four completed trading bars") +
        "; no overnight targets. Sessions=" + std::to_string(result.sessions) +
        "; initial training sessions=" + std::to_string(result.training_sessions) +
        "; bad rows=" + std::to_string(result.bad_rows) +
        "; duplicates=" + std::to_string(result.duplicates) + "; " + result.protection;
    if (!session_only) {
        build_full_session(result, raw, panel, asset, session, dates, confirmations, held_prices);
        return result;
    }
    std::vector<double> returns;
    std::vector<int> slots;
    bar_returns(panel, session, returns, slots);
    result.windows = make_bar_windows(panel, asset, jump_filter ? &raw : nullptr, &returns);
    if (result.windows.empty())
        throw std::invalid_argument("no complete intraday windows for ticker");
    for (auto& w : result.windows) {
        const auto it =
            std::lower_bound(panel.time_key.begin(), panel.time_key.end(), w.forecast_time * 1000);
        if (it != panel.time_key.end() && *it == w.forecast_time * 1000)
            w.emit = confirmations[static_cast<std::size_t>(it - panel.time_key.begin())] == 0;
    }
    for (std::size_t i = 0; i < panel.num_bars(); ++i) {
        const auto time = panel.time_key[i] / 1000;
        if (i == 0 || panel.date[i] != panel.date[i - 1])
            result.session_starts.push_back(time);
        else
            for (auto missing = panel.time_key[i - 1] / 1000 + bar_seconds; missing < time;
                 missing += bar_seconds) {
                result.return_times.push_back(missing);
                result.returns.push_back(std::nan(""));
                result.return_slots.push_back(
                    slots[i - 1] < 0
                        ? -1
                        : slots[i - 1] +
                              static_cast<int>((missing - panel.time_key[i - 1] / 1000) / bar_seconds));
            }
        double r = panel.at(returns, i, asset);
        // A return spanning an absent close is not a single-bar observation.
        if (slots[i] < 0 || (slots[i] > 0 && (i == 0 || panel.date[i - 1] != panel.date[i] ||
                                              slots[i - 1] + 1 != slots[i] ||
                                              !std::isfinite(panel.at(panel.close, i - 1, asset)))))
            r = std::nan("");
        result.return_times.push_back(time);
        result.returns.push_back(r);
        result.return_slots.push_back(slots[i]);
    }
    return result;
}

}  // namespace risk
