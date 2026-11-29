"""Exports the repository's results to the dashboard's JSON files (dashboard/data/).

Reads the matched single-stock results, stock lists and architecture diagrams.
Rerun it whenever those results change:

    python dashboard/tools/export_data.py
"""
import csv
import json
import re
import shutil
import subprocess
from datetime import date
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "dashboard" / "data"
ASSETS = REPO / "dashboard" / "assets"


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
    commit = subprocess.run(["git", "-C", str(REPO), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    print("exporting dashboard data")

    # ---- datasets
    datasets = {}
    for ds in ("synthetic", "b3_real"):
        assets = rows(REPO / "data" / ds / "assets.csv")
        datasets[ds] = [{"ticker": a["ticker"], "name": a.get("name", ""), "sector": a.get("sector", "")} for a in assets]
    write("datasets.json", datasets)

    # ---- matched comparison (native engine, every stock)
    comp = REPO / "single_stock" / "comparison"
    report = (comp / "report.txt").read_text(encoding="utf-8").splitlines()
    code_line = next((l for l in report if l.startswith("Code:")), "")
    windows = dict(re.findall(r"(synthetic|b3_real) (\d+) sessions", report[2]))
    write("comparison.json", {
        "summary": typed(rows(comp / "summary.csv")),
        "by_stock": typed(rows(comp / "by_stock.csv")),
        "by_hour": typed(rows(comp / "by_hour.csv")),
        "diebold_mariano": typed(rows(comp / "diebold_mariano.csv")),
        "windows": {dataset: int(windows[dataset]) for dataset in datasets},
        "code": code_line.replace("Code: ", ""),
    })

    write("evaluation.json", {
        "feed_faults": typed(rows(comp / "feed_faults.csv")),
        "xpet3_cost": typed(rows(comp / "xpet3_cost.csv")),
    })

    for name in ("replay.svg", "evaluation.svg"):
        shutil.copyfile(REPO / "architecture" / name, ASSETS / name)
        print(f"  assets/{name}")

    write("meta.json", {"generated": date.today().isoformat(), "commit": commit})


if __name__ == "__main__":
    main()
