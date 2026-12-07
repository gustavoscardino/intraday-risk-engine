# Single-stock replay and model comparison

The C++20 replay evaluates EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR
for one stock at a time. The four models share forecast times, observed return
targets, confidence, exposure and the 40-session rolling calibration schedule.
The replay builds shared numerical and feed-processing code from [`common/`](../common/).
The executable is named `realized_caviar`.

See the [architecture](../docs/architecture/), [published results](../evaluation/comparison/) and [ATAM evaluation](../evaluation/atam/).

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
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Thesis configuration: recorded 15-minute bars and a daily rolling fit.
./build/replay/realized_caviar --data data/b3_real --ticker PETR4 \
  --window-days 40 --refit daily --diurnal on --confidence .99 --exposure 100000 \
  --out build/results/shared_b3_real_PETR4

# Controlled once-only calibration, short exposure and 95% confidence.
./build/replay/realized_caviar --data data/synthetic --ticker XPET3 \
  --refit once --exposure -200000 --confidence .95 \
  --out build/results/short_XPET3
```

On Windows, `replay\build.bat` builds and tests with WinLibs GCC (put first in the PATH
when installed: `winget install --id BrechtSanders.WinLibs.POSIX.UCRT -e`). The programs carry a
UTF-8 manifest, so project folders with accents in their names work.

`./replay/build.sh` builds and tests. `replay/run_shared.sh` runs simulated XPET3 and B3 PETR4.
Equivalent `.bat` scripts are supplied for Windows. Shared-run scripts forward
additional CLI arguments to both runs.

| Option | Meaning | Default |
|---|---|---|
| `--data FOLDER --ticker SYMBOL` | 15-minute dataset and selected stock | required |
| `--prices FILE` | alternate 15-minute price CSV | `prices_15m.csv` |
| `--out FOLDER` | output folder | `results/synthetic` |
| `--session-only` | same-session reference and matched issuance after the first hour | off |
| `--window-days N` | initial and rolling training sessions in shared mode | 40 (half the sessions if fewer) |
| `--refit once\|daily` | common calibration schedule for all models | daily |
| `--exposure E` | signed monetary exposure, negative for shorts | 100000 |
| `--confidence C` | confidence in (.5, 1) | .99 |
| `--lambda L` | fixes the EWMA decay in (0, 1) | estimated at each calibration |
| `--diurnal on\|off` | shared mode: baselines on returns divided by the U profile | on |
| `--caviar-only` | disable the matched baselines | all four models |
| `--no-jump-filter` | shared mode: let every isolated price jump into the features and baselines | filter on |

The [five-second experiment](https://github.com/gustavoscardino/intraday-risk-engine/tree/39bd787ba1e72b6059b8bfa3bfb9cc38b8cbe115/archive/high_frequency/) has its own entry point.

## Timing and comparison

The standard replay schedules the 28 15-minute targets from 10:00 to 17:00 on each
reference session date. The opening return is `log(close/open)`; later targets use intraday
close-to-close returns. When an endpoint is missing, the corresponding outcome is unscored.
Alternate price files use the reference dates and the same grid.

The variance models start at the open with the states fitted through the previous close and
the target slot's scale factor. Realized-CAViaR starts with the last four completed trading
returns from the previous session. Each new bar replaces the oldest return. No overnight gap
is treated as an intraday return. Up to two interior missing prices can be bridged when each
session segment has observed endpoints. Merging returns preserves the aggregate move and can
change realized variance.

In the fault experiment, the shared jump filter flags isolated jumps and waits for the next
valid same-session observation. Confirmed prices enter the state at confirmation time. The
variance models continue to issue on missing inputs using held EWMA variance or expected GARCH
variance. Realized-CAViaR withholds when its features or latest price are unavailable.
`availability.csv` reports issuance and outcome availability per model and slot.
The clean accuracy comparison uses the reference archives with `--no-jump-filter`. Fault
scenarios apply screening on both sides and score paired forecasts on the same reference
outcomes.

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

**Accuracy by session period.** The comparison reports matching observed outcomes for the full
session, 10:00–11:00 and 11:00 onward. The `--session-only` reference uses the original feature
and issuance rules. Its post-opening results are paired against the full-session version
on identical stock-bar outcomes.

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

`evaluation/run_comparison.bat` / `evaluation/run_comparison.sh` build, test, and run
`evaluation/tools/compare_all.py`: one replay per stock of `data/synthetic` and
`data/b3_real` with the estimation window **fixed** at 40 sessions, the same for
every model (a window derived from the file's length would make a forecast
depend on how many sessions follow it), then
consolidated tables in the versioned folder `evaluation/comparison/`:

| File | Content |
|---|---|
| `report.txt` | the tables below, readable, with the configuration and the commit |
| `summary.csv` | per dataset and model: exceptions pooled over the stocks, Kupiec / CC rejections, mean pinball, stocks with the lowest loss, latency, state size |
| `by_stock.csv` | the backtest of every stock and model |
| `by_period.csv` | issued and scored counts, exceptions, and pooled pinball loss by session period and replay rule |
| `primary_comparison.csv` | B3 paired CAViaR minus GARCH-t loss with a five-session block-bootstrap interval |
| `shock_response.csv` | issuance and timing of the first screened forecast and recovery on scripted shocks |
| `by_hour.csv` | exceptions per hour of the target start, pooled over the stocks |
| `diebold_mariano.csv` | every pair of models, per stock and pooled: mean pinball-loss difference, DM statistic, p-value and Holm-adjusted p-value |
| `feed_faults.csv` | matched counts and forecast availability on clean and degraded records |
| `xpet3_cost.csv` | three XPET3 benchmark runs for model-stage and daily fit timings |

Diebold-Mariano tests whether two models have the same expected pinball loss,
with a Newey-West variance (Bartlett weights, lag `4 (n/100)^(2/9)`); p-values
are asymptotic and are also reported Holm-adjusted for multiple comparisons
(families: the six pooled pairs of a dataset; the 15 stocks of a pair). The pooled test uses, at each target time, the mean loss
difference over the stocks, so the common market moves are not counted as
independent evidence. The raw runs stay in `evaluation/results/comparison/` (not versioned).
`--confidence C` and `--jobs N` are passed through.

## Feed faults and timing

From the repository root after building the Release executable:

```sh
python3 evaluation/tools/compare_feed_faults.py --binary build/replay/realized_caviar \
  --out evaluation/comparison/feed_faults.csv
```

The fault script replays the published datasets using the thesis settings. It runs combined and individual faults. File-order faults measure archived record order because the loader sorts by market timestamp. The XPET3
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
the other (see finding R-6 in the [earlier evaluation](https://github.com/gustavoscardino/intraday-risk-engine/tree/39bd787ba1e72b6059b8bfa3bfb9cc38b8cbe115/archive/atam/)). Restrictions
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
the models and `write_results()` writes the reports. See [replay.hpp](include/rcaviar/replay.hpp).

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
./build/replay/rcaviar_fit observations.csv .05
python3 replay/tests/reference/crosscheck_scipy.py \
  build/replay/rcaviar_fit
cmake -S . -B build-sanitize \
  -DCMAKE_BUILD_TYPE=Debug -DRCAVIAR_SANITIZE=ON
cmake --build build-sanitize --parallel
ctest --test-dir build-sanitize --output-on-failure
```

`rcaviar_fit` accepts `aggregate_return,realized_variance,target_return` and
returns fitted parameters/diagnostics as JSON. SciPy is only a validation
dependency. No ES, portfolio covariance, options, EVT or live market-data
connector is included in the thesis replay.
