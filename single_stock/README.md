# Single-stock replay and model comparison

The C++20 replay evaluates EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR
for one stock at a time. The four models share forecast times, observed return
targets, confidence, exposure and the 40-session rolling calibration schedule.
The replay builds shared numerical and feed-processing code from [`common/`](../common/).
The executable is named `realized_caviar`.

See the [architecture](../architecture/), [published results](comparison/) and [ATAM evaluation](atam/).

## Build and run

Requires CMake and a C++20 compiler. On Fedora:

```sh
sudo dnf install gcc-c++ cmake ninja-build
# Optional independent estimator validation:
sudo dnf install python3-scipy
# Optional address/undefined-behavior sanitizer runtimes:
sudo dnf install libasan libubsan
```

From the repository root:

```sh
cmake -S single_stock/source -B single_stock/build -DCMAKE_BUILD_TYPE=Release
cmake --build single_stock/build --parallel
ctest --test-dir single_stock/build --output-on-failure

# Thesis configuration: recorded 15-minute bars and a daily rolling fit.
./single_stock/build/realized_caviar --data data/b3_real --ticker PETR4 \
  --window-days 40 --refit daily --diurnal on --confidence .99 --exposure 100000 \
  --out single_stock/results/shared_b3_real_PETR4

# Controlled once-only calibration, short exposure and 95% confidence.
./single_stock/build/realized_caviar --data data/synthetic --ticker XPET3 \
  --refit once --exposure -200000 --confidence .95 \
  --out single_stock/results/short_XPET3
```

On Windows, `single_stock\build.bat` builds and tests with WinLibs GCC (put first in the PATH
when installed: `winget install --id BrechtSanders.WinLibs.POSIX.UCRT -e`). The programs carry a
UTF-8 manifest, so project folders with accents in their names work.

`./single_stock/build.sh` builds and tests. `run_shared.sh` runs simulated XPET3 and B3 PETR4.
Equivalent `.bat` scripts are supplied for Windows. Shared-run scripts forward
additional CLI arguments to both runs.

| Option | Meaning | Default |
|---|---|---|
| `--data FOLDER --ticker SYMBOL` | 15-minute dataset and selected stock | required |
| `--prices FILE` | alternate 15-minute price CSV | `prices_15m.csv` |
| `--out FOLDER` | output folder | `results/synthetic` |
| `--window-days N` | initial and rolling training sessions in shared mode | 40 (half the sessions if fewer) |
| `--refit once\|daily` | common calibration schedule for all models | daily |
| `--exposure E` | signed monetary exposure, negative for shorts | 100000 |
| `--confidence C` | confidence in (.5, 1) | .99 |
| `--lambda L` | fixes the EWMA decay in (0, 1) | estimated at each calibration |
| `--diurnal on\|off` | shared mode: baselines on returns divided by the U profile | on |
| `--caviar-only` | disable the matched baselines | all four models |
| `--no-jump-filter` | shared mode: let every isolated price jump into the features and baselines | filter on |

The [five-second experiment](../archive/high_frequency/) has its own entry point.

## Timing and comparison

The replay uses the existing loader and return conventions: first bar
`log(close/open)`, then intraday close-to-close. The full asset grid is loaded,
but only the selected instrument is modeled. No target crosses the session
close. A missing price inside the feature hour merges the two returns around it
(the squared returns of any partition of the hour add up to an unbiased realized
variance) and leaves the aggregate return exact, so one missing bar no longer
removes four forecasts and a two-bar halt after a shock does not hide it; a
window with three or more missing prices, or without the price at its start or
end, is skipped. A missing future target does not suppress an observed feature update. Baselines process every available
bar, including session warmup, and missing grid slots advance GARCH by its
conditional expectation. GARCH uses zero-mean standardized t innovations; no
EVT. These are single-instrument baselines, not the enriched portfolio outputs
of the other executables.

**Jump filter (shared mode, default on).** The causal jump filter shared by the
three engines (`common/include/riskcommon/jump_filter.hpp`) runs over every stock
of the file before the features are built, so its market-move rule sees the whole
market: an isolated jump is held one bar, removed if the next bar undoes it (a
bad tick), let in at full size otherwise. The features, the baselines' returns
and the targets the models are fitted on come from the filtered prices; the
forecasts are scored on the targets as printed (`target_return` in
`forecasts.csv`), as in the portfolio engines, so the filter never changes the
outcomes. Its decisions are written to `jump_events.csv` and counted in
`report.txt`. On the degraded synthetic feed it removes the bad ticks before they
enter |R| and RV (a unit test checks that the realized variances come back to
those of the clean feed).

**Diurnal profile (shared mode, default on).** Intraday volatility is U-shaped:
the first bars of a session are several times more volatile than midday. At each
calibration the baselines estimate the U factor `s_k` of each slot on the
training window (winsorized mean absolute return, normalized to mean `s^2 = 1`,
the `ewma` module's estimator), run their filters on `r / s_k` and scale the
forecast by the factor of the target bar. This is how `ewma` and `garch_t` treat
intraday returns. Without it, a GARCH-t fitted on raw returns absorbs the U shape
into fat tails (nu about 5 instead of 7) and its midday VaR is too wide: on the
15 synthetic stocks it had 0.57% exceptions at 99% (Kupiec rejected for 9 of 15),
against 0.98% (0 of 15) with the profile (measured with a 60-session window). The profile is written to
`diurnal_profile.csv` (last calibration). `--diurnal off` restores raw returns.

**EWMA lambda.** Estimated at each calibration by Gaussian predictive
quasi-likelihood on the training window (first quarter as burn-in, Brent on
[0.80, 0.999]), as in the `ewma` module; `--lambda L` fixes it. Names follow the
repository's definitions: **EWMA-N (ref)** is RiskMetrics (`--diurnal off
--lambda .94`: fixed lambda, raw returns); **EWMA-N** has the estimated lambda
and/or the U profile.

**Opening hour.** CAViaR needs one hour of returns of the same session, so the
first targets of each session start at 11:00 (the 10:00-10:45 bars are never
targets). All models are scored on the same targets, so the comparison is fair,
but it does not cover the opening hour. `report.txt` states the evaluated range
and `backtest_by_hour.csv` breaks the coverage down by hour.

Daily mode fits at the first forecast of each new session, using only labels
whose targets ended before that session. The training window rolls by N
sessions. High-frequency daily boundaries use integer timeline days (86400s)
and explicit gaps; shared mode uses the dataset's sessions. High-frequency N
is the number of timeline sessions touched by the initial training half.
Once mode retains its fitted coefficients while updating filter state.
CAViaR replays observed training features with unobserved labels masked as NaN.
A later failed refit retains the previous filter and records `previous_fit`;
initial fit failure is an error. A non-converged but usable optimizer candidate
is identified in the parameter CSV. No optimization occurs during model updates.

At least 100 observed training labels are required for CAViaR, and at least 100
observed returns are required for calibrating the volatility models.

**EWMA-t.** The EWMA-N sigma (same filter, lambda and U profile) with a
unit-variance Student-t tail, as in the `ewma` module: at each calibration nu is
the maximum-likelihood fit (Brent on [2.5, 60], `garch_t`'s estimator) on the
window's one-step-ahead standardized EWMA residuals (first quarter as burn-in).
EWMA-N against EWMA-t isolates the tail; EWMA-t against GARCH-t the volatility
dynamics.

## Comparison over every stock

`run_comparison.bat` / `run_comparison.sh` build, test, and run
`tools/compare_all.py`: one replay per stock of `data/synthetic` and
`data/b3_real` with the estimation window **fixed** at 40 sessions, the same for
every model (a window derived from the file's length would make a forecast
depend on how many sessions follow it), then
consolidated tables in the versioned folder `comparison/`:

| File | Content |
|---|---|
| `report.txt` | the tables below, readable, with the configuration and the commit |
| `summary.csv` | per dataset and model: exceptions pooled over the stocks, Kupiec / CC rejections, mean pinball, stocks with the lowest loss, latency, state size |
| `by_stock.csv` | the backtest of every stock and model |
| `by_hour.csv` | exceptions per hour of the target start, pooled over the stocks |
| `diebold_mariano.csv` | every pair of models, per stock and pooled: mean pinball-loss difference, DM statistic, p-value and Holm-adjusted p-value |
| `feed_faults.csv` | matched counts and forecast availability on clean and degraded records |
| `xpet3_cost.csv` | three XPET3 benchmark runs for model-stage and daily fit timings |

Diebold-Mariano tests whether two models have the same expected pinball loss,
with a Newey-West variance (Bartlett weights, lag `4 (n/100)^(2/9)`); p-values
are asymptotic and are also reported Holm-adjusted for multiple comparisons
(families: the six pooled pairs of a dataset; the 15 stocks of a pair). The pooled test uses, at each target time, the mean loss
difference over the stocks, so the common market moves are not counted as
independent evidence. The raw runs stay in `results/comparison/` (not versioned).
`--confidence C` and `--jobs N` are passed through.

## Feed faults and timing

From the repository root after building the Release executable:

```sh
python3 single_stock/tools/compare_feed_faults.py --binary single_stock/build/realized_caviar \
  --out single_stock/comparison/feed_faults.csv
```

The fault script replays the published datasets using the thesis settings. The XPET3
timing experiment runs the XPET3 replay with the same study settings and the native benchmark defaults
(2,000,000 updates in batches of 1,000) and records update and fit timings separately.

## Model and monetary risk

For decimal log returns:

```text
R_t = sum(r_j)
RV_t = sum(r_j * r_j)
q_(t+1) = beta0 + beta1*q_t + beta2*abs(R_t) + beta3*sqrt(RV_t)
```

The recursion advances on every complete feature window. Its target horizon
is the one in the table, independent of update frequency. Estimation minimizes
exact mean pinball loss with deterministic multi-start Nelder-Mead, return
scaling, and a retained empirical constant-quantile candidate. A daily refit also
tries the previous calibration, as a candidate and as one more start, so it never
ends on a worse optimum than yesterday's parameters when those still fit the new
window better. |R| and RV of the same hour are close substitutes, so the loss is
nearly flat along a direction of (beta2, beta3): calibrations of nearly equal loss
can sit far apart, and a few changed observations move the optimum from one to
the other (see finding R-6 in the [earlier evaluation](../archive/atam/)). Restrictions
`beta0,beta2,beta3 <= 0` and `0 <= beta1 <= .995` preserve nonpositive quantiles
and stability. They are additional modeling choices, not a global optimality
guarantee. The model implements this repo's explicit realized-variance equation.

Longs fit the lower tail of `r`; shorts fit the lower tail of `-r`, i.e. the
upper asset-return tail. Features are unchanged because they use absolute
returns and squared returns. Forecast CSV quantiles are expressed in the
original asset direction. For signed exposure E and that quantile q:

```text
VaR = -E * expm1(q)
realized P&L = E * expm1(realized log return)
```

The exposure is fixed within a run. It is not a portfolio, fills or cash-account
simulation. Backtests remain in signed-return units, which also permits zero
exposure as a statistical experiment.

## Output contract

| File | Content |
|---|---|
| `forecasts.csv` | one row per model and forecast, original-direction log quantile, features, signed exposure, monetary VaR/P&L, target, exception and evaluation flag |
| `risk_15m.csv` | normalized risk rows for the selected horizon; one confidence per run |
| `backtest_summary.csv` | per-model exception rate, Kupiec, Christoffersen independence/CC and mean signed-return pinball |
| `backtest_by_hour.csv` | per model and hour of the target start: n, exceptions, rate, Kupiec p |
| `diurnal_profile.csv` | U factor per slot of the last calibration (shared mode with `--diurnal on`) |
| `params_daily.csv` | calibration effective time, training bounds, model/phase, status, fit time and coefficients (EWMA `lambda` included); includes once-only fits too |
| `benchmark.csv` | mean/p50/p95/p99 ns per forecast, inverse mean latency throughput, persistent model-state bytes, timed updates and batch size |
| `report.txt` | configuration, comparison conventions, metrics and measurement boundaries |

Pending forecasts are emitted with NaN target/P&L, blank exception and
`evaluated=0`. They are never counted as successful observations. Primary
selection depends on target intervals, not future availability. Independence
transitions are counted only for adjacent observed target intervals, excluding
sessions and missing targets. P-values are asymptotic; small 1% tail samples
have low power. No empirical superiority is implied by compilation or tests.

The new CSVs have a **normalized comparison schema**; consumers of the previous
CAViaR `var_long_100000` column must use `exposure` and `var`. They do not copy
all the portfolio-specific columns of the other modules. Timestamps remain
integer seconds: synthetic relative time or exchange-local wall-clock epoch
seconds in shared mode, not necessarily UTC instants.

Latency measures, per forecast, the model update(s) + return quantile +
monetary VaR, timed **in batches of 1000 forecasts** over the out-of-sample
sequence (repeated to at least 2 million per model). A single update takes
10-20 ns, below the 100 ns resolution of the Windows clock, so timing each call
measured the clock: all models reported about 56 ns. Batches spread the clock
overhead to about 0.1 ns per update. The mean is total time / updates; p50/p95/p99
are percentiles of the batch means. Inputs are prepared beforehand, so common
feature construction, lookups, CSV, scoring and fitting are excluded. The
baselines consume all intervening observations of their timeline (including
the division by the U factor). State bytes count the persistent numeric state:
CAViaR coefficients and quantile; EWMA variance and lambda per phase; GARCH
filter and tail factor per phase; the U profile shared by the baselines.
This is model-stage latency, not end-to-end feed latency or a scaling benchmark
of the existing portfolio engines. Fit durations are recorded separately.

## C++ replay API

`shared_input()` prepares the recorded 15-minute inputs. `run_replay()` executes
the models and `write_results()` writes the reports. See [replay.hpp](source/include/rcaviar/replay.hpp).

## Validation

C++ tests cover recurrence, loss, monetary conversion for longs/shorts,
pending forecasts, gaps, scaling, daily rolling
fits, failed-fit fallback, common target sets and causal calibration.
Executable-level Python tests independently reconstruct training features,
pinball loss, forecast direction, exposure, and CSV metrics. They also perturb future prices to check the first forecast.
The shared clean, degraded and B3 datasets are replayed by CTest; the jump filter
is checked on the degraded synthetic feed (features back towards the clean feed's,
targets scored as printed). CTest also runs the tests of the shared library
(`common/`).

If SciPy is installed, CTest additionally compares the C++ estimator against an
independent linear-programming quantile-regression oracle at fixed persistence
values, on three deterministic conditional-quantile simulations. It permits a
2% objective gap on those fixtures; it does not prove global optimality.

```sh
./single_stock/build/rcaviar_fit observations.csv .05
python3 single_stock/source/tests/reference/crosscheck_scipy.py \
  single_stock/build/rcaviar_fit
cmake -S single_stock/source -B single_stock/build-sanitize \
  -DCMAKE_BUILD_TYPE=Debug -DRCAVIAR_SANITIZE=ON
cmake --build single_stock/build-sanitize --parallel
ctest --test-dir single_stock/build-sanitize --output-on-failure
```

`rcaviar_fit` accepts `aggregate_return,realized_variance,target_return` and
returns fitted parameters/diagnostics as JSON. SciPy is only a validation
dependency. No ES, portfolio covariance, options, EVT or live market-data
connector is included in the thesis replay.
