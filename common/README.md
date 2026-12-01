# Shared replay code

The replay builds reusable statistical and feed-processing code from this directory.

| Directory | Used in the single-stock replay |
|---|---|
| [`ewma/`](ewma/) | EWMA variance update, estimation of the decay factor and time-of-day volatility profile |
| [`garch_t/`](garch_t/) | GARCH fitting, distribution and optimization routines, market data, backtests and the adapter for the jump filter |
| [`include/riskcommon/`](include/riskcommon/) and [`src/`](src/) | Causal jump filter and shared risk types. |

The four-model replay and its calibration schedule are implemented in [`replay/`](../replay/). The [historical portfolio engines and results](https://github.com/gustavoscardino/intraday-risk-engine/tree/cb7a1bc1cdf5b0c5a5540c7fcc2b1cab4665843f/archive) are preserved in the pre-restructure snapshot.
