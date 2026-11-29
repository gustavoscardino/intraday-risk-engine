# Shared replay code

The single-stock replay and the earlier portfolio experiments build the same reusable source files from this directory.

| Directory | Used in the single-stock replay |
|---|---|
| [`ewma/`](ewma/) | EWMA variance update, estimation of the decay factor and time-of-day volatility profile |
| [`garch_t/`](garch_t/) | GARCH fitting, distribution and optimization routines, market data, backtests and the adapter for the jump filter |
| [`include/riskcommon/`](include/riskcommon/) and [`src/`](src/) | Causal jump filter and shared risk types. The archived portfolio interface and covariance baseline live in [`archive/portfolio_common/`](../archive/portfolio_common/). |

The four-model replay and its calibration schedule are implemented in [`single_stock/`](../single_stock/). See the [archive](../archive/) for the portfolio engines and their results.
