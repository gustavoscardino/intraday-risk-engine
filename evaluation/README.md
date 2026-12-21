# Replay evaluation

Start with the [published report](comparison/report.txt) for the 30-stock comparison or the
[ATAM assessment](ATAM.md) for the seven engineering requirements. The thesis and website use
the files in [comparison/](comparison/).

## Reproduce the results

Run from the repository root with CMake, a C++20 compiler and Python 3.10 or newer.
The evaluation scripts use the Python standard library. Installing SciPy also enables
the independent fit check when CMake configures the build.

### Forecast accuracy

```sh
evaluation/run_comparison.sh --jobs 4
```

On Windows, run `evaluation\run_comparison.bat --jobs 4`. The wrapper builds and tests the
engine, then runs [compare_all.py](tools/compare_all.py). Each stock runs twice, once
for the full session and once for the same-session reference. Both runs use recorded
prices without jump screening, daily fits on 40 sessions and 99% confidence by default.

Open `evaluation/results/comparison/report.txt` for the new report. The per-stock files
are in `evaluation/results/raw/`. Git ignores both directories. Use `--out DIR` to choose
where to write the consolidated tables. Passing `--out evaluation/comparison` explicitly
overwrites the published accuracy results. Use a separate directory for a subset such
as `--datasets synthetic` or a different confidence level.

### Feed faults, shocks and timing

After building, run the following commands. On Windows, substitute the path to
`realized_caviar.exe` and use one line per command.

```sh
python3 evaluation/tools/compare_feed_faults.py --binary build/engine/realized_caviar \
  --out evaluation/results/comparison/feed_faults.csv
python3 evaluation/tools/check_replay.py --binary build/engine/realized_caviar \
  --timing-out evaluation/results/comparison/repeatability_cost.csv \
  --shocks-out evaluation/results/comparison/shock_response.csv
python3 evaluation/tools/collect_cost.py --binary build/engine/realized_caviar \
  --out evaluation/results/comparison
python3 evaluation/tools/paired_inference.py evaluation/results/comparison
```

[compare_feed_faults.py](tools/compare_feed_faults.py) builds temporary faulty feeds and
compares them against clean replays with screening enabled on both sides. It scores
paired forecasts against the original returns. We test eight faults individually and together in a ninth feed per dataset. We report unpaired forecasts separately. See the [data guide](../data/) for details.

[check_replay.py](tools/check_replay.py) tests repeatability, changes future prices at
three cutoffs, measures XPET3 costs and compares screened and unscreened forecasts at
two scripted shocks. Timing varies across machines and runs.

[collect_cost.py](tools/collect_cost.py) runs XPET3 sequentially in 41 fresh
processes. The published Linux run used `taskset -c 4` before the Python command.
The script randomizes update order with seed 2026 and checks that non-timing
outputs match. The order column uses 0 for Realized-CAViaR, 1 for EWMA-Normal,
2 for GARCH-t and 3 for EWMA-t. Daily fits retain the engine's original order.

[paired_inference.py](tools/paired_inference.py) also works directly on
`evaluation/comparison` to reproduce the statistics from the saved measurements.
To collect only the combined scenario, pass `--benchmarks-only`
to the feed comparison with a separate output path. It writes daily counts next
to that file. Running the full comparison produces the same daily counts.

The paired bootstrap uses 10,000 draws (seed 2026). It resamples whole runs for
update times and circular five-session blocks for fits and feed comparisons. All
models use the same sampled indices. For fits each draw uses the same dates in
every run, then takes the median of the run medians. Feed draws keep stocks together. Among matched forecasts with non-zero
reference VaR, frequency is the share with different VaR before rounding.
For these changed pairs we calculate 100 × |degraded VaR − reference VaR| / |reference VaR|.
Each draw pools the non-zero changes from all selected sessions, repeating
them when a session is drawn again. The median and 95th percentile use linear
interpolation at zero-based rank (n − 1)p. Both frequency and withholding use the pooled counts. Inference is conditional on the
recorded faults. Withholding uses reference forecasts as the denominator.
Each gap is model A minus B. The interval uses the 2.5th and 97.5th percentiles
before adjustment. The two-sided p-value counts absolute centered draws at
least as large as the absolute observed gap, adding one to numerator and
denominator. Holm adjusts the six pairs within each metric, dataset and scenario.
Identical zero withholding rates give a constant zero gap and p = 1.

[replay.py](tools/replay.py) holds the common replay settings, command invocation and CSV helpers.

## Published files

| File | Content |
|---|---|
| `report.txt` | readable tables, configuration and source revision |
| `summary.csv` | per dataset and model: exceptions pooled over the stocks, Kupiec / CC rejections, mean pinball, stocks with the lowest loss, latency, state size |
| `by_stock.csv` | the backtest of every stock and model |
| `by_period.csv` | issued and scored counts, exceptions, and pooled pinball loss by session period and replay rule |
| `shock_response.csv` | issuance and timing of the first screened forecast and recovery on scripted shocks |
| `by_hour.csv` | exceptions per hour of the target start, pooled over the stocks |
| `diebold_mariano.csv` | every pair of models, per stock and pooled: mean pinball-loss difference, DM statistic, p-value and Holm-adjusted p-value |
| `feed_faults.csv` | frequency, median and 95th percentile among changes, availability and paired scores |
| `xpet3_cost.csv` | 41 XPET3 benchmark runs for model-stage and daily fit timings |
| `daily_cost.csv` | fitting times by XPET3 session, model and run |
| `daily_faults.csv` | combined faults by trading day, with eligible, changed and availability counts and a space-separated list of non-zero absolute percentage changes |
| `paired_inference.csv` | paired timing gaps (ns or ms) and differences in frequency, conditional median, conditional 95th percentile and withheld share (percentage points), with intervals and raw and adjusted p-values |

Diebold-Mariano tests whether two models have the same expected pinball loss,
with a Newey-West variance (Bartlett weights, lag `4 (n/100)^(2/9)`); p-values
are asymptotic and are also reported Holm-adjusted for multiple comparisons
(families: the six pooled pairs of a dataset; the 15 stocks of a pair). The pooled test uses, at each target time, the mean loss
difference over the stocks, so the common market moves are not counted as
independent evidence.
