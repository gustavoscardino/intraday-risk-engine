# Single-stock replay and model comparison

The C++20 replay evaluates EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR
for one stock at a time. The four models share forecast times, observed return
targets, confidence, exposure and the 40-session rolling calibration schedule.
The executable is named `realized_caviar`.

See the [architecture](../docs/architecture/), [published results](../evaluation/comparison/) and [ATAM evaluation](../evaluation/ATAM.md).

## Source layout

Start at [the CLI](apps/replay.cpp). It reads the input with [load_replay_input](src/data/input.cpp),
then calls [run_replay](src/replay.cpp) to generate forecasts and [write_results](src/results.cpp) to
write the reports. In `Replay::run()`, each window goes through any scheduled refit, delayed price
confirmations and the current forecast. Benchmarking and scoring follow the replay.

| Directory | Responsibility |
|---|---|
| [`src/models/`](src/models/) | [EWMA](src/models/ewma.cpp), [GARCH-t](src/models/garch.cpp) and [Realized-CAViaR](src/models/caviar.cpp) fitting and updates |
| [`src/data/`](src/data/) | Market data, jump filtering, return series and forecast windows |
| [`src/`](src/) | Replay, numerical methods, backtesting and reporting |
| [`include/risk/`](include/risk/) | Public headers for the `risk_engine` library |
| [`apps/`](apps/) and [`wasm/`](wasm/) | Command-line programs and WebAssembly bindings |
| [`tests/`](tests/) | Unit tests, output checks and the SciPy reference fit |

The [historical portfolio engines and results](https://github.com/gustavoscardino/intraday-risk-engine/tree/39bd787ba1e72b6059b8bfa3bfb9cc38b8cbe115/archive) remain in the pre-restructure snapshot.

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
./build/engine/realized_caviar --data data/b3_real --ticker PETR4 \
  --window-days 40 --refit daily --diurnal on --confidence .99 --exposure 100000 \
  --out build/results/shared_b3_real_PETR4

# Controlled once-only calibration, short exposure and 95% confidence.
./build/engine/realized_caviar --data data/synthetic --ticker XPET3 \
  --refit once --exposure -200000 --confidence .95 \
  --out build/results/short_XPET3
```

On Windows, `engine\build.bat` builds and tests with WinLibs GCC (put first in the PATH
when installed: `winget install --id BrechtSanders.WinLibs.POSIX.UCRT -e`). The programs carry a
UTF-8 manifest, so project folders with accents in their names work.

`./engine/build.sh` builds and tests. `engine/run_examples.sh` runs simulated XPET3 and B3 PETR4.
Equivalent `.bat` scripts are supplied for Windows. The example scripts forward
additional CLI arguments to both runs.

| Option | Meaning | Default |
|---|---|---|
| `--data FOLDER --ticker SYMBOL` | 15-minute dataset and selected stock | required |
| `--prices FILE` | alternate 15-minute price CSV | `prices_15m.csv` |
| `--out FOLDER` | output folder | `results/synthetic` |
| `--session-only` | same-session reference and matched issuance after the first hour | off |
| `--window-days N` | initial and rolling training sessions | 40 (half the sessions if fewer) |
| `--refit once\|daily` | common calibration schedule for all models | daily |
| `--exposure E` | signed monetary exposure, negative for shorts | 100000 |
| `--confidence C` | confidence in (.5, 1) | .99 |
| `--lambda L` | fixes the EWMA decay in (0, 1) | estimated at each calibration |
| `--diurnal on\|off` | all models on returns divided by the U profile | on |
| `--caviar-only` | disable the matched baselines | all four models |
| `--no-jump-filter` | let every isolated price jump into the features and baselines | filter on |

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

The scheduled replay accepts an optional `arrival_timestamp` on each price row.
A receipt exactly at the issue time is available for that forecast. While a price
is overdue, the engine replays the current session from its opening state, screening
all stocks with the information available at each deadline. Once deliveries catch
up, the engine restores the corrected history without revising published forecasts.
This mode assumes same-day receipts. Model-stage timings exclude this extra work.

**Diurnal profile (default on).** Intraday volatility is U-shaped:
the first bars of a session are several times more volatile than midday. At each
calibration the engine estimates the U factor `s_k` of each slot on the
training window (winsorized mean absolute return, normalized to mean `s^2 = 1`).
All four models run their filters on `r / s_k` and scale the forecast by the factor of the
target bar. Realized-CAViaR also fits adjusted targets and constructs both four-bar
features from adjusted returns. A merged return uses the root mean square of the
factors for its constituent slots. Without the profile, a GARCH-t fitted on raw returns absorbs the U shape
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
whose targets ended before that session. The training window spans the preceding N sessions in the dataset.
Once mode retains its fitted coefficients while updating filter state.
CAViaR replays observed training features with unobserved labels masked as NaN.
A later failed refit retains the previous filter and records `previous_fit`;
initial fit failure is an error. When a search stops before convergence, the engine
uses the estimate if valid and records `not_converged` in `params_daily.csv`.
Each EWMA search has a default limit of 200 iterations. EWMA-N reports the
decay search, and EWMA-t reports both the shared decay and its own tail fit.
A fixed decay skips the decay search. No optimization occurs during model updates.

At least 100 observed training labels are required for CAViaR, and at least 100
observed returns are required for calibrating the volatility models.

**EWMA-t.** Both EWMA models share the same variance filter, lambda and U profile.
At each calibration, EWMA-t estimates the degrees of freedom of a unit-variance
Student-t distribution by maximum likelihood using Brent's method on [2.5, 60].
The fit uses one-step-ahead standardized EWMA residuals after discarding the
first quarter of the window as burn-in.

**GARCH-t.** The replay fits a zero-mean GARCH(1,1) with standardized Student-t
innovations. Comparing EWMA-N with EWMA-t isolates the effect of the tail
distribution. Comparing EWMA-t with GARCH-t isolates the volatility dynamics.

## Evaluation

The [evaluation guide](../evaluation/) covers the 30-stock comparison, feed faults,
shock response, timing and the published CSV files. Fresh runs go to
`evaluation/results/` by default.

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
| `diurnal_profile.csv` | U factor per slot of the last calibration (with `--diurnal on`) |
| `params_daily.csv` | calibration effective time, training bounds, model, status, fit time and coefficients (EWMA `lambda` included); includes once-only fits too |
| `benchmark.csv` | mean/p50/p95/p99 ns per forecast, inverse mean latency throughput, persistent model-state bytes, timed updates and batch size |
| `report.txt` | configuration, comparison conventions, metrics and measurement boundaries |

Pending forecasts are emitted with NaN target/P&L, blank exception and
`evaluated=0`. They are never counted as successful observations. Primary
selection depends on target intervals, not future availability. Independence
transitions are counted only for adjacent observed target intervals, excluding
sessions and missing targets. P-values are asymptotic; small 1% tail samples
have low power. No empirical superiority is implied by compilation or tests.

The `phase` and `mu` columns in `params_daily.csv` remain for compatibility.
The 15-minute replay uses a single phase (0) and fixes the GARCH mean at zero.
Timestamps are integer seconds in synthetic relative time or exchange-local wall-clock time.

Latency measures, per forecast, the model update(s) + return quantile +
monetary VaR, timed **in batches of 1000 forecasts** over the out-of-sample
sequence (repeated to at least 2 million per model). A single update takes
10-20 ns, below the 100 ns resolution of the Windows clock, so timing each call
measured the clock: all models reported about 56 ns. Batches spread the clock
overhead to about 0.1 ns per update. The mean is total time / updates; p50/p95/p99
are percentiles of the batch means. Inputs are prepared beforehand, so common
feature construction, lookups, CSV, scoring and fitting are excluded. The
baselines consume all intervening observations of their timeline (including
the division by the U factor). The state size includes the CAViaR coefficients
and quantile, EWMA variance and lambda, GARCH filter and tail factor, and
the U profile shared by all four models.
The benchmark measures model updates. Fit durations are recorded separately.

## C++ replay API

[`risk::load_replay_input()`](include/risk/input.hpp) prepares the 15-minute inputs.
[`risk::run_replay()`](include/risk/replay.hpp) executes the models and
`risk::write_results()` writes the reports.

The replay fits one stock at a time. EWMA-N and EWMA-t share a scalar variance.
The jump filter still reads the full panel to distinguish market-wide moves from isolated jumps.
The WebAssembly tail calculator uses both VaR and expected shortfall factors.

## Validation

C++ tests cover recurrence, loss, monetary conversion for longs/shorts,
pending forecasts, gaps, scaling, daily rolling
fits, failed-fit fallback, common target sets and causal calibration.
Executable-level Python tests independently reconstruct training features,
pinball loss, forecast direction, exposure, and CSV metrics. They also perturb future prices to check the first forecast.
The shared clean, degraded and B3 datasets are replayed by CTest; the jump filter
is checked on the degraded synthetic feed (features back towards the clean feed's,
targets scored as printed). CTest also runs the [jump filter unit tests](tests/test_jump_filter.cpp).

To compare a saved executable with a new build, run the following from the repository root.
Use the same compiler and build settings for both binaries. The check compares all output files
across seven cases covering daily and single fits, degraded prices, short exposure, session-only
windows, unfiltered prices and CAViaR alone. It ignores measured durations and throughput.

```sh
python3 engine/tests/reference/compare_replays.py path/to/saved/realized_caviar build/engine/realized_caviar
```

If SciPy is installed, CTest additionally compares the C++ estimator against an
independent linear-programming quantile-regression oracle at fixed persistence
values, on three deterministic conditional-quantile simulations. It permits a
2% objective gap on those fixtures; it does not prove global optimality.

```sh
./build/engine/rcaviar_fit observations.csv .05
python3 engine/tests/reference/crosscheck_scipy.py \
  build/engine/rcaviar_fit
cmake -S . -B build-sanitize \
  -DCMAKE_BUILD_TYPE=Debug -DRCAVIAR_SANITIZE=ON
cmake --build build-sanitize --parallel
ctest --test-dir build-sanitize --output-on-failure
```

`rcaviar_fit` accepts `aggregate_return,realized_variance,target_return` and
returns fitted parameters/diagnostics as JSON. SciPy is only a validation
dependency. No ES, portfolio covariance, options, EVT or live market-data
connector is included in the thesis replay.
