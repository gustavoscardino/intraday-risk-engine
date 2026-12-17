"""Exports the repository's results to the site's JSON files (site/data/).

Reads the matched single-stock results, stock lists and architecture diagrams.
Rerun it whenever those results change:

    python site/tools/export_data.py
"""
import csv
import json
import re
import shutil
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "site" / "data"
ASSETS = REPO / "site" / "assets"


def rows(path):
    with open(path, newline="", encoding="utf-8") as f:
        return [r for r in csv.DictReader(f) if not next(iter(r.values()), "").startswith("#")]


def num(v):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return v
    return None if x != x else (int(x) if x.is_integer() and "." not in str(v) and "e" not in str(v).lower() else x)


def typed(rs):
    return [{k: num(v) for k, v in r.items()} for r in rs]


def write(name, obj):
    (OUT / name).write_text(json.dumps(obj, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    print(f"  data/{name}")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    ASSETS.mkdir(parents=True, exist_ok=True)
    print("exporting site data")

    # ---- datasets
    datasets = {}
    for ds in ("synthetic", "b3_real"):
        assets = rows(REPO / "data" / ds / "assets.csv")
        datasets[ds] = [{"ticker": a["ticker"], "name": a.get("name", ""), "sector": a.get("sector", "")} for a in assets]
    write("datasets.json", datasets)

    # ---- matched comparison (native engine, every stock)
    comp = REPO / "evaluation" / "comparison"
    report = (comp / "report.txt").read_text(encoding="utf-8").splitlines()
    windows = dict(re.findall(r"(synthetic|b3_real) (\d+) sessions", report[2]))
    write("comparison.json", {
        "summary": typed(rows(comp / "summary.csv")),
        "by_stock": typed(rows(comp / "by_stock.csv")),
        "by_period": typed(rows(comp / "by_period.csv")),
        "primary_comparison": typed(rows(comp / "primary_comparison.csv")),
        "by_hour": typed(rows(comp / "by_hour.csv")),
        "diebold_mariano": typed(rows(comp / "diebold_mariano.csv")),
        "windows": {dataset: int(windows[dataset]) for dataset in datasets},
    })

    write("evaluation.json", {
        "feed_faults": typed(rows(comp / "feed_faults.csv")),
        "shock_response": typed(rows(comp / "shock_response.csv")),
        "xpet3_cost": typed([{k: v for k, v in r.items() if k != "order"} for r in rows(comp / "xpet3_cost.csv")]),
    })

    for name in ("replay-components.svg", "replay.svg", "evaluation.svg"):
        shutil.copyfile(REPO / "docs" / "architecture" / name, ASSETS / name)
        print(f"  assets/{name}")



if __name__ == "__main__":
    main()
