# 15-minute market data

Both datasets use the same CSV format. The engine reads `assets.csv` and `prices_15m.csv`.
Use the versioned snapshots to reproduce the [published evaluation](../evaluation/).

| Dataset | Stocks | Sessions | Bars | Dates |
|---|---:|---:|---:|---|
| [Synthetic](synthetic/) | 15 | 150 | 62,970 | 2026-03-02 to 2026-10-02 |
| [B3](b3_real/) | 15 | 87 | 36,278 | 2026-07-17 to 2026-11-19 |

Run the commands below from the repository root. The Python tools use the standard library.

## Synthetic market

[generate_synthetic.cpp](tools/generate_synthetic.cpp) reproduces the five study CSVs
with seed `20260302`. Build it independently with a C++20 compiler.

```sh
mkdir -p build
c++ -std=c++20 -O2 data/tools/generate_synthetic.cpp -o build/generate_synthetic
build/generate_synthetic --out build/generated/synthetic
diff -qr data/synthetic build/generated/synthetic
```

The simulator combines market, sector and stock-specific shocks across five sectors.
It models leverage, calm and agitated regimes, opening and closing auctions and
stock-specific intraday volatility. For three low-priced stocks the BRL 0.01 tick
represents a substantial fraction of a typical price move.

Most sessions have 28 bars per stock from 10:00 to 17:00. A simulated market crash
halts trading for two bars. A separate earnings shock affects XVAR3.
[scenario.csv](synthetic/scenario.csv) records these events and retains a historical
options annotation. [simulation_truth.csv](synthetic/simulation_truth.csv) records
the model parameters.

The simulator also writes `prices_15m_degraded.csv` for engine regression tests.
The comparative evaluation uses the Python fault injector for both datasets.

## Historical B3 prices

The [B3 snapshot](b3_real/) preserves Yahoo Finance bars in São Paulo local time.
A missing bar has no row. The first recorded close is 13:00 on 2026-07-31 and
11:00 on 2026-10-26 and 2026-11-16.

[fetch_b3.py](tools/fetch_b3.py) downloads recent bars for the same 15 stocks.
Yahoo provides a rolling history, so a fresh download cannot recreate the study period.

```sh
python3 data/tools/fetch_b3.py --out build/downloaded/b3_real
```

The downloader converts bar starts to closing times, skips the current session and
appends sessions after the last stored date. Use `--replace` to rebuild a download
from scratch. If a stock has no completed sessions, the script stops before writing.

## Fault injection

[inject_faults.py](tools/inject_faults.py) writes one copy per scenario. The same stock can then be replayed on the clean and degraded feeds:

```
python data/tools/inject_faults.py            # every scenario, for synthetic and b3_real
python data/tools/inject_faults.py --list     # what each scenario does
python data/tools/inject_faults.py --data b3_real --only bad_ticks,stale
```

Each copy is a complete dataset folder, `data/faults/<dataset>/<scenario>/`, that the replay reads
with `--data`. For example, `build/engine/realized_caviar --data data/faults/b3_real/stale --ticker PETR4`. Next
to the faulty `prices_15m.csv` it holds `faults.csv`, the list of every fault injected (`fault`,
`timestamp` of the affected bar, `ticker`, `detail`), so a data-quality check can be scored against
the truth.

| Scenario | What goes wrong |
|---|---|
| `missing_1pct`, `missing_5pct`, `missing_20pct` | 1%, 5% or 20% of the rows never arrive |
| `halt` | a stock has no row for a whole session (3 times) |
| `out_of_order` | about 0.6% of the rows arrive with a later bar in the same session |
| `delay` | each eligible row has a 0.5% chance of arriving 2–4 bars late |
| `stale` | a quote freezes (same price, volume 0) for 10 bars (3 times) |
| `bad_ticks` | 10 single wrong closes, 5–10% off; the next bar is right again |
| `truncated` | the feed stops 2 hours before the close (3 sessions) |
| `clock_shift` | one session stamped one hour late (a time-zone error) |
| `bad_values` | 0.5% of the rows with a zero, negative, empty or non-numeric field |
| `unadjusted_split` | a 2-for-1 split the feed did not adjust: one stock's prices halve from a session's open on (an artificial −50% overnight gap) |
| `late_listing` | a stock only starts trading after the first quarter of the sessions |
| `everything` | moderate doses of every recoverable fault together |

Each dataset and scenario has its own fixed seed. Git ignores the generated copies in
`data/faults/`. The scheduled replay uses the optional `arrival_timestamp` column
to distinguish the time of receipt from the bar close. The injector sets receipt to the
later bar's timestamp for reordered rows and to the designated delivery bar for delays.
Both experiments keep deliveries within the session. Without this column, each row is
available at its close regardless of file order.

At each deadline the replay screens only rows received by that time across all stocks.
While rows are outstanding, it recomputes the session from its opening state using the
available prices in market order. Once all rows arrive, it catches up the model states
without changing past forecasts. Daily fits use the settled history. The jump event
log describes that settled history. The separate session-only reference mode does
not support arrival timestamps.

## File formats

**`prices_15m.csv`** — one row per stock per bar:

| Column | Meaning |
|---|---|
| `timestamp` | **closing** time of the bar, `YYYY-MM-DD HH:MM:SS`, São Paulo local time (the 10:00–10:15 bar is stamped `10:15:00`) |
| `ticker` | stock code |
| `open`, `high`, `low`, `close` | open, high, low and close prices of the bar (BRL) |
| `volume` | number of shares traded in the bar |
| `arrival_timestamp` | optional receipt time, same format and date as `timestamp`, at or after the close. For duplicate rows the earliest receipt wins, with ties resolved by file order. |

A bar without trades has no row.

**`assets.csv`** — `ticker`, `name`, `sector`, `market_beta` (true beta in the synthetic market;
empty for B3).

**`scenario.csv`** — `day`, `timestamp`, `event`: scripted events of the synthetic market.

**`simulation_truth.csv`** — true parameters of each process (market, sectors and each stock):
`daily_vol` (daily volatility), `alpha`, `gamma_leverage`, `beta` (GJR-GARCH dynamics), `nu`
(degrees of freedom of the t), `market_beta`, `sector_loading` and `diurnal_bend` (strength of the
intraday U shape).
