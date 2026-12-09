# Single-stock replay architecture

The thesis evaluates four models in one C++ replay. Each run selects a single stock and gives the four models the same forecast schedule and observed targets. The input price panel lets the jump filter distinguish an isolated jump from a market-wide move. The observed return used for scoring comes from the recorded prices.

![Forecast and calibration loops in the single-stock replay](replay.svg)

[Figure source](../thesis/generate_figures.py) · [Replay implementation](../../replay/src/replay.cpp) · [Input preparation](../../replay/src/shared_data.cpp)

The three evaluation criteria use different measurements. Forecast accuracy uses the observed outcomes. The timing benchmark isolates model calculations on prepared inputs and records daily fitting separately. The fault experiment pairs forecasts from the original and degraded records and counts forecasts lost under degradation.

![Three evaluation criteria for the study](evaluation.svg)

[Mermaid source](evaluation.mmd) · [Comparison results](../../evaluation/comparison/) · [Thesis, Chapters 3 and 4](../thesis/main.pdf)

The component and replay loop SVGs share a generator with thesis Figures 5 and 6. To regenerate both diagrams, run this from the repository root.

```sh
uv run --with matplotlib --with scipy python -c 'import runpy; figures = runpy.run_path("docs/thesis/generate_figures.py"); figures["replay_components"](); figures["replay_architecture"]()'
```

To regenerate the evaluation diagram, run the Mermaid CLI in this directory.

```sh
npx -y @mermaid-js/mermaid-cli@11.4.2 -i evaluation.mmd -o evaluation.svg -b white
```

Then run `python site/tools/export_data.py` from the repository root to refresh the site copies.
