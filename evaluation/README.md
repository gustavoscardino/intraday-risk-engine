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
  --timing-out evaluation/results/comparison/xpet3_cost.csv \
  --shocks-out evaluation/results/comparison/shock_response.csv
```

[compare_feed_faults.py](tools/compare_feed_faults.py) builds temporary faulty feeds and
compares them against clean replays with screening enabled on both sides. It scores
paired forecasts against the original returns. The fixed fault scenario uses the archived degraded
synthetic feed and a reproducible copy of the B3 archive with the same fault settings. See the [data guide](../data/) for details.

[check_replay.py](tools/check_replay.py) tests repeatability, changes future prices at
three cutoffs, measures XPET3 costs and compares screened and unscreened forecasts at
two scripted shocks. Timing varies across machines and runs.

[replay.py](tools/replay.py) holds the common replay settings, command invocation and CSV helpers.

## Published files

| File | Content |
|---|---|
| `report.txt` | readable tables, configuration and source revision |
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
independent evidence.
