# Single-stock replay architecture

The thesis evaluates four models in one C++ replay. Each run selects a single stock and gives the four models the same forecast schedule and observed targets. The input price panel lets the jump filter distinguish an isolated jump from a market-wide move. The observed return used for scoring comes from the recorded prices.

![Flow of prices through the single-stock replay](replay.svg)

[Mermaid source](replay.mmd) · [Replay implementation](../single_stock/source/src/replay.cpp) · [Input preparation](../single_stock/source/src/shared_data.cpp)

The three evaluation criteria use different measurements. Forecast accuracy uses the observed outcomes. The timing benchmark isolates model calculations on prepared inputs and records daily fitting separately. The fault experiment pairs forecasts from the original and degraded records and counts forecasts lost under degradation.

![Three evaluation criteria for the study](evaluation.svg)

[Mermaid source](evaluation.mmd) · [Comparison results](../single_stock/comparison/) · [Thesis, Chapters 3 and 4](../docs/thesis/main.pdf)

To regenerate the SVGs, run the Mermaid CLI in this directory:

```sh
npx -y @mermaid-js/mermaid-cli@11.4.2 -i replay.mmd -o replay.svg -b white
npx -y @mermaid-js/mermaid-cli@11.4.2 -i evaluation.mmd -o evaluation.svg -b white
```

Then run `python dashboard/tools/export_data.py` from the repository root to refresh the dashboard copies.
