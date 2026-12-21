# ATAM for the single-stock replay

The Architecture Tradeoff Analysis Method (ATAM) connects the study's requirements to the design decisions and the evidence available for each one. This assessment covers the C++ replay used in the thesis. One run selects one stock and fits EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR on the same 40-session schedule. All four share the session grid and target definition. Each model issues independently, and the accuracy comparison uses matching recorded outcomes. See the [architecture views](../docs/architecture/) and [thesis requirements](../docs/thesis/main.pdf).

The team checks that the experiment is repeatable and measures daily fitting separately from model updates. Accuracy is reported through exceedances, quantile loss and paired tests. The feed-fault and shock experiments report how forecast values and availability change, with a separate benchmark for the shock response.

## Quality scenarios and evidence

| Requirement | Stimulus and response measure | Result |
|---|---|---|
| NF1. Causality | Replace or truncate prices after each of three XPET3 cutoffs and compare forecasts issued and calibrations in effect by the cutoff. Compare scoring fields for targets that had ended by then. | Met at all three cutoffs. Perturbation changed later forecasts in each case. |
| NF2. Reproducibility | Repeat the same XPET3 run three times. Compare all output CSV values excluding timing. Rebuild the 30-stock comparison and the feed-fault counts. | Met. The three repeat runs agreed. The 30-stock rerun reproduced the reported accuracy and the fault CSV matched the recorded counts. |
| NF3. Computational cost | On XPET3, measure the update time and persistent numeric state of all four models. Measure fitting separately, with a 1,000 ms limit for each model's daily fit in this benchmark. | Met. The longest fit took 48.952 ms, and the [timing results](comparison/xpet3_cost.csv) report update time and numeric state for all models. |
| NF4. Stability under feed faults | For each fault and the combined scenario, report how often VaR changed, the median and 95th percentile among changes, and the share of reference forecasts withheld. | Under combined faults on B3, median changes ranged from 1.81% to 3.12% and the 95th percentiles from 8.37% to 15.01%. See [fault results](comparison/feed_faults.csv). |
| NF5. Shock response | Replay the XPET3 market crash and XVAR3 earnings shock with and without screening. For each model, report the time to its first screened forecast and its VaR ratio to the unscreened forecast at the same time. | Measured at both shocks. Realized-CAViaR reached 1.000 in both cases against the 0.95 benchmark, issuing immediately on XPET3 and one bar later on XVAR3. The variance models issued at the XVAR3 shock with 13–14% of unscreened VaR and recovered at the next bar. See [shock responses](comparison/shock_response.csv). |
| NF6. Extensibility | Inspect the native replay for model-specific state and calls to fit and update models. Outside the model implementations, these must be confined to at most two native replay files. | Met. The inspection found [replay.hpp](../engine/include/risk/replay.hpp) and [replay.cpp](../engine/src/replay.cpp). |
| NF7. Implementation | Build and test the single-process C++ replay, with CSV input and output. | Met. The clean build passed all seven CTest checks on the verification host. |

## Risks, sensitivities and trade-offs

The unresolved risk is forecast instability under damaged inputs. On B3, the combined-fault replay omitted 906 Realized-CAViaR reference forecasts. The variance models issued on the entire grid. Only matched forecasts with different VaR enter the median and 95th percentile. Availability and stability therefore need to be read together.

The tested daily fitting cost is a low concern at the study's 15-minute interval. Screening also preserved the first comparable VaR after both scripted shocks. Those results apply to the XPET3 benchmark and the two tested events.

- A shared forecast grid supports paired comparisons. Missing inputs can suppress Realized-CAViaR while the variance models continue with their missing-return updates.
- The jump filter holds an isolated move until the next observation. That protects against bad ticks, with a delay when the move is genuine. Scoring uses recorded prices so screening can change inputs without changing the evaluation target.
- The rolling calibration uses the same history length for every model. Keeping fitting and model updates separate exposes different cost rankings. Timing of prepared-input updates leaves validation, feature preparation and output outside the measured path.
- Central orchestration makes it straightforward to hold the schedule and measurement boundary constant. Adding a model still requires editing the orchestration and reviewing its output and test coverage.
- At each scheduled issue time the replay screens prices received by that deadline. It restores the model state as late prices arrive without revising past forecasts. Arrival times are simulated and all prices due to arrive do so within the session.

## Reproduce the checks

From the repository root on Linux or macOS:

```sh
engine/build.sh
python3 evaluation/tools/check_replay.py --binary build/engine/realized_caviar
python3 evaluation/tools/compare_all.py --out /tmp/var-accuracy
python3 evaluation/tools/compare_feed_faults.py \
  --binary build/engine/realized_caviar --out /tmp/var-feed-faults.csv
```

The [evaluation guide](README.md) describes how to save the timing and shock results. The CSVs in [`comparison/`](comparison/) preserve the measurements used in the thesis. The [historical evaluation](https://github.com/gustavoscardino/intraday-risk-engine/tree/39bd787ba1e72b6059b8bfa3bfb9cc38b8cbe115/archive/atam/) records the earlier three-engine design and scenarios.
