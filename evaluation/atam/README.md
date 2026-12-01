# ATAM for the single-stock replay

The Architecture Tradeoff Analysis Method (ATAM) connects the study's requirements to the design decisions and the evidence available for each one. This assessment covers the C++ replay used in the thesis. One run selects one stock and fits EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR on the same 40-session schedule. All four share the session grid and target definition. Each model issues independently, and the accuracy comparison uses matching recorded outcomes. See the [architecture views](../../docs/architecture/) and [thesis requirements](../../docs/thesis/main.pdf).

The team needs a repeatable forecasting experiment, timing that distinguishes daily fitting from model updates, and a measurement of how missing or erroneous prices affect the forecasts. Accuracy is reported through exceedances, quantile loss and paired tests rather than a threshold that a particular model must pass.

## Quality scenarios and evidence

| Requirement | Stimulus and response measure | Result |
|---|---|---|
| NF1. Causality | Replace or truncate prices after each of three XPET3 cutoffs. Compare forecasts issued and calibrations effective through the cutoff. Truncation may remove a row whose target lies after the cutoff. | Met at all three cutoffs. Perturbation changed later forecasts in each case. |
| NF2. Reproducibility | Repeat the same XPET3 run three times. Compare all output CSV values excluding timing. Rebuild the 30-stock comparison and the feed-fault counts. | Met. The three repeat runs agreed. The 30-stock rerun reproduced the reported accuracy and the fault CSV matched the recorded counts. |
| NF3. Computational cost | Time model calculations with prepared inputs. Measure fitting separately, with a 1,000 ms upper limit per model and stock. | Met on XPET3. The longest fit in the thesis benchmark was 42.337 ms. The [timing evidence](../comparison/xpet3_cost.csv) also records per-update cost and numeric state. |
| NF4. Stability under feed faults | Change the recorded price feed. Count VaR thresholds that shift by more than 5% and record missing forecasts. The faulty synthetic test allows 1% affected and includes unpaired forecasts. Combined faults allow 10% affected among paired forecasts. | **Unmet in the principal fault experiments.** Affected shares were 2.43–13.99% on the faulty synthetic feed, 11.88–26.62% with combined simulated faults and 14.33–26.79% with combined B3 faults. See [fault counts](../comparison/feed_faults.csv). |
| NF5. Genuine shocks | Replay two scripted events with screening enabled and disabled. At the first forecast issued with screening, the screened-to-unscreened VaR ratio must be at least 0.95. The criterion uses Realized-CAViaR on XPET3 for the market crash and on XVAR3 for the earnings shock. | Met for both events. Both ratios were 1.000 at the matched forecast times. CAViaR issued immediately for XPET3 and one bar later for XVAR3. The variance models issued at the XVAR3 shock with 13–14% of unscreened VaR and recovered at the next bar. See [shock responses](../comparison/shock_response.csv). |
| NF6. Extensibility | Inspect the native replay for model-specific orchestration outside model code. The limit is two files. | Met under the stated static check. Model-specific state and dispatch are in [replay.hpp](../../replay/include/rcaviar/replay.hpp) and [replay.cpp](../../replay/src/replay.cpp). This is a source-level estimate. |
| NF7. Implementation | Build and test the single-process C++ replay, with CSV input and output. | Met. The clean build passed all seven CTest checks on the verification host. |

## Risks, sensitivities and trade-offs

The unresolved risk is forecast instability under damaged inputs. On B3, the combined-fault replay omitted 830 Realized-CAViaR reference forecasts. The variance models issued on the entire grid. The affected share describes the paired VaR values that could still be compared. Availability and stability therefore need to be read together.

The tested daily fitting cost is a low concern at the study's 15-minute interval. Screening also preserved the first comparable VaR after both scripted shocks. Those results apply to the XPET3 benchmark and the two tested events.

- A shared forecast grid supports paired comparisons. Missing inputs can suppress Realized-CAViaR while the variance models continue with their missing-return updates.
- The jump filter holds an isolated move until the next observation. That protects against bad ticks, with a delay when the move is genuine. Scoring uses recorded prices so screening can change inputs without changing the evaluation target.
- The rolling calibration uses the same history length for every model. Keeping fitting and model updates separate exposes different cost rankings. Timing of prepared-input updates leaves validation, feature preparation and output outside the measured path.
- Central orchestration makes it straightforward to hold the schedule and measurement boundary constant. Adding a model still requires editing the orchestration and reviewing its output and test coverage.
- The loader sorts by market timestamp, and alternate feeds reuse the reference session grid. The file-order scenarios measure archival disorder. A live deadline requires arrival timestamps.

## Reproduce the checks

From the repository root on Linux or macOS:

```sh
replay/build.sh
python3 evaluation/atam/check_replay.py --binary build/replay/realized_caviar
python3 evaluation/tools/compare_all.py --out /tmp/var-accuracy
python3 evaluation/tools/compare_feed_faults.py \
  --binary build/replay/realized_caviar --out /tmp/var-feed-faults.csv
```

The replay checks print fresh timing summaries. The CSVs in [`comparison/`](../comparison/) preserve the measurements used in the thesis. The [historical evaluation](https://github.com/gustavoscardino/intraday-risk-engine/tree/cb7a1bc1cdf5b0c5a5540c7fcc2b1cab4665843f/archive/atam/) records the earlier three-engine design and scenarios.
