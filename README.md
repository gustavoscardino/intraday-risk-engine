# Intraday Value at Risk for Equities: Model Comparison and Evaluation of Computational Cost and Feed Resilience

This capstone compares **EWMA-Normal, EWMA-t, GARCH-t and Realized-CAViaR** in a shared single-stock replay. Every model estimates 99% Value at Risk for the same next 15-minute interval. The study uses 15 simulated stocks and 15 B3 stocks and evaluates forecast accuracy, computational cost and resilience to degraded price feeds.

[Read the thesis](docs/thesis/main.pdf) · [View the architecture](docs/architecture/) · [See the experimental results](evaluation/comparison/) · [Read the ATAM](evaluation/atam/)

| Directory | Contents |
|---|---|
| [`replay/`](replay/) | C++ replay, model orchestration, tests and WebAssembly bindings |
| [`evaluation/`](evaluation/) | Experiment scripts, architecture evaluation and published tables |
| [`common/`](common/) | Shared numerical, market-data and price-screening code |
| [`data/`](data/) | Versioned price datasets, stock lists and fault injection |
| [`site/`](site/) | Bilingual results, model explanations and interactive replay |
| [`docs/`](docs/) | Architecture diagrams, thesis, press release, banner, course guidelines and presentation materials |

The earlier portfolio engines, historical evaluation and live-feed experiments are preserved at the `archive-before-restructure` tag. [Earlier experiments](https://github.com/gustavoscardino/intraday-risk-engine/tree/cb7a1bc1cdf5b0c5a5540c7fcc2b1cab4665843f/archive)

## Build and run the thesis comparison

The native CMake entry point is at the repository root. Run `replay/build.sh` on Linux or macOS, or `replay\build.bat` on Windows, to build and test only.

Install CMake, a C++20 compiler and Python 3.10 or newer. From the repository root, build and test the replay and run it across both datasets:

```sh
evaluation/run_comparison.sh
```

On Windows, run `evaluation\run_comparison.bat`. The [replay guide](replay/README.md) gives single-stock commands and the procedure for regenerating the fault results. The results directory also contains the three XPET3 timing runs used in the thesis.

Start the site locally with `python -m http.server 8080 -d site` and open <http://localhost:8080>. The site includes a prebuilt WebAssembly replay. The published thesis results come from the native runs.
