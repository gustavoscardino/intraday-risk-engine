# Intraday Value at Risk for Equities

This capstone studies how accurately four models forecast 99% Value at Risk (VaR) for the next 15 minutes, how much they cost to run, and how their forecasts change when price records contain faults. The C++20 engine replays recorded prices for one stock at a time. It compares **EWMA-Normal, EWMA-t, GARCH-t, and Realized-CAViaR** on the same return targets, beginning at the market open.

[Explore the project website](https://intraday-risk-engine-dashboard.vercel.app/) · [GitHub Pages backup](https://gustavoscardino.github.io/intraday-risk-engine/) · [Read the thesis (PDF)](docs/thesis/main.pdf) · [View the final presentation (PDF)](docs/presentation/Apresentacao_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.pdf) · [Editable presentation (PowerPoint)](docs/presentation/Apresentacao_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.pptx)

## What the study found

The experiment refits each model daily using the preceding 40 trading sessions. It covers 15 simulated stocks and 15 equities listed on B3, the Brazilian stock exchange. The B3 dataset has 47 evaluation sessions after the initial training window. [Dataset details](data/README.md)

- **Forecast accuracy.** GARCH-t had the lowest mean quantile loss on both datasets and came closest to the 1% exception target on B3, with a 1.38% exception rate. [Comparison report](evaluation/comparison/report.txt)
- **Computational cost.** On the XPET3 benchmark, Realized-CAViaR had the fastest updates with prepared inputs and the slowest daily refits. The benchmark covers one simulated stock on one machine. [Timing results](evaluation/comparison/xpet3_cost.csv)
- **Feed resilience.** Under combined faults, GARCH-t had the smallest median absolute percentage change in VaR (1.47% in the simulation and 1.81% on B3). Realized-CAViaR had the largest (2.89% and 3.12%, respectively) and withheld 4.65% of its reference forecasts on B3. [Fault results](evaluation/comparison/feed_faults.csv)

## Run the native replay

From the repository root, with CMake 3.16 or newer, a C++20 compiler, and Python 3.10 or newer:

```sh
engine/build.sh
./build/engine/realized_caviar --data data/b3_real --ticker PETR4 \
  --window-days 40 --no-jump-filter --out build/petr4
```

This builds and tests the engine, then runs the four-model comparison for PETR4 using the thesis accuracy settings. Start with `build/petr4/forecasts.csv` for forecast-level output and `build/petr4/backtest_summary.csv` for the backtest. On Windows, use `engine\build.bat` to build and test. [CLI options and Windows notes](engine/README.md)

To rerun the accuracy comparison across all 30 stocks and write fresh tables to `build/comparison/`:

```sh
evaluation/run_comparison.sh --out build/comparison
```

On Windows, run `evaluation\run_comparison.bat --out build\comparison`. The evaluation guide also covers feed-fault experiments, timing runs, and architecture checks. [Evaluation guide](evaluation/README.md)

## Run the website locally

```sh
python -m http.server 8080 -d site
```

Open <http://localhost:8080> to explore the models, view the published native results, or run the interactive replay with the included WebAssembly engine. [Website development guide](site/README.md)

## Repository layout

| Directory | Contents |
|---|---|
| [`engine/`](engine/) | C++ risk models, price screening, replay, tests, and native and WebAssembly entry points |
| [`evaluation/`](evaluation/) | Reproduction scripts, published tables, and [architecture evaluation](evaluation/ATAM.md) |
| [`data/`](data/) | Price snapshots, synthetic market generator, B3 downloader, and fault injector |
| [`site/`](site/) | Static project website and interactive replay |
| [`docs/`](docs/) | Thesis, [architecture diagrams](docs/architecture/), presentation, press release, and banner |

The native and WebAssembly builds use the same engine library and [CMake entry point](CMakeLists.txt). Open the repository root in VS Code. Git ignores local settings in `.vscode/`.

The `archive-before-restructure` tag preserves the earlier portfolio engines, historical evaluation, and live-feed experiments. [Earlier experiments](https://github.com/gustavoscardino/intraday-risk-engine/tree/archive-before-restructure/archive)
