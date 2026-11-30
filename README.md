# Intraday Value at Risk for Equities: Model Comparison and Evaluation of Computational Cost and Feed Resilience

This capstone compares **EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR** in a shared single-stock replay. Every model estimates 99% Value at Risk for the same next 15-minute interval. The study uses 15 simulated stocks and 15 B3 stocks and evaluates forecast accuracy, computational cost and resilience to degraded price feeds.

[Read the thesis](docs/thesis/main.pdf) · [View the architecture](architecture/) · [See the experimental results](single_stock/comparison/) · [Read the ATAM](single_stock/atam/)

| Directory | Contents |
|---|---|
| [`single_stock/`](single_stock/) | C++ replay, model orchestration, tests, experiment scripts and published tables |
| [`common/`](common/) | Shared numerical, market-data and price-screening code |
| [`data/`](data/) | Versioned price datasets, stock lists and fault injection |
| [`architecture/`](architecture/) | Diagrams of the replay and evaluation |
| [`dashboard/`](dashboard/) | Bilingual results, model explanations and interactive replay |
| [`docs/`](docs/) | Thesis, press release, banner, course guidelines and presentation materials |
| [`archive/`](archive/) | Earlier portfolio engines, architecture evaluation, diagrams and live-feed experiments |

## Build and run the thesis comparison

Install CMake, a C++20 compiler and Python 3.10 or newer. From the repository root, build and test the replay and run it across both datasets:

```sh
single_stock/run_comparison.sh
```

On Windows, run `single_stock\run_comparison.bat`. The [replay guide](single_stock/README.md) gives single-stock commands and the procedure for regenerating the fault results. The results directory also contains the three XPET3 timing runs used in the thesis.

Start the dashboard locally with `python -m http.server 8080 -d dashboard` and open <http://localhost:8080>. The dashboard includes a prebuilt WebAssembly replay. The published thesis results come from the native runs.
