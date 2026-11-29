# Earlier experiments

These folders preserve work from earlier stages of the project. The [thesis](../docs/thesis/main.pdf) reports the [single-stock replay](../single_stock/) and its [matched results](../single_stock/comparison/).

| Directory | Contents |
|---|---|
| [`ewma/`](ewma/) | EWMA portfolio replay, data quality controls and backtests |
| [`garch_t/`](garch_t/) | Portfolio GARCH-t, dynamic correlation, tail risk, option revaluation and simulated market generation |
| [`atam/`](atam/) | Earlier three-engine architecture evaluation. Its results also preserve the underlying evidence for the thesis checks on causality, repeatability, genuine shocks and extensibility. |
| [`high_frequency/`](high_frequency/) | Earlier five-second price replay and scenario tests |
| [`architecture/`](architecture/) | Original three-engine diagrams |
| [`data/`](data/) and [`portfolio_common/`](portfolio_common/) | Portfolio-only fixtures, interface and covariance baseline |
| [`dashboard/`](dashboard/) | Former portfolio and ATAM views, snapshots and live-feed design notes |
| [`DECISIONS.md`](DECISIONS.md) | Earlier design decisions and scope |

The archived C++ engines still build with their own CMake projects. They use code from [`common/`](../common/) and the versioned datasets in [`data/`](../data/). For example, `bash archive/ewma/build.sh` builds EWMA on Linux. For the current evaluation, see the [single-stock ATAM](../single_stock/atam/). Run the earlier evaluation from `archive/atam/` after building the portfolio engines if you need to rerun its scenarios. Saved reports retain the names and paths from the experiments that produced them.
