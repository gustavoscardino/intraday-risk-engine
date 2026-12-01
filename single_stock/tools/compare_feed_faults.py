"""Replay the same single-stock feed faults with all four VaR models."""

import argparse
import csv
import math
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[2]
INDIVIDUAL = ("missing_1pct", "halt", "truncated", "stale", "bad_ticks", "bad_values",
              "duplicates", "out_of_order", "delay")
MODELS = ("EWMA-N", "EWMA-t", "GARCH-t", "Realized-CAViaR")


def read_csv(path):
    with path.open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def replay(binary, work, dataset, scenario, prices, ticker):
    output = work / "replay" / dataset / scenario / ticker
    command = [
        str(binary), "--data", str(ROOT / "data" / dataset), "--ticker", ticker,
        "--prices", str(prices), "--out", str(output), "--window-days", "40",
        "--refit", "daily", "--diurnal", "on", "--confidence", ".99",
        "--exposure", "100000",
    ]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"{dataset}/{scenario}/{ticker}: {result.stderr.strip()}")
    forecasts = {model: {} for model in MODELS}
    for row in read_csv(output / "forecasts.csv"):
        key = (ticker, row["forecast_time"], row["target_time"])
        model = row["model"]
        prediction = float(row["var"])
        if key in forecasts[model] or not math.isfinite(prediction):
            raise ValueError(f"{dataset}/{scenario}/{ticker}: invalid or duplicate VaR for {model} at {key}")
        forecasts[model][key] = (prediction, float(row["quantile"]), float(row["target_return"]))
    opportunities = {model: {} for model in MODELS}
    for row in read_csv(output / "availability.csv"):
        key = (ticker, row["forecast_time"], row["target_time"])
        opportunities[row["model"]][key] = row["status"]
    return dataset, scenario, forecasts, opportunities


def summarize(dataset, scenario, model, clean, faulty, availability):
    paired = clean.keys() & faulty.keys()
    comparable = {key for key in paired if clean[key][0] > 0}
    shifted = sum(abs(faulty[key][0] / clean[key][0] - 1) > .05 for key in comparable)
    scored = {key for key in paired if math.isfinite(clean[key][2])}
    clean_errors = [clean[key][2] - clean[key][1] for key in sorted(scored)]
    faulty_errors = [clean[key][2] - faulty[key][1] for key in sorted(scored)]

    def mean_pinball_bp(errors):
        return 1e4 * math.fsum(e * (.01 - (e < 0)) for e in errors) / len(errors) if errors else math.nan

    clean_loss, faulty_loss = map(mean_pinball_bp, (clean_errors, faulty_errors))
    return {
        "dataset": dataset, "scenario": scenario, "model": model,
        "kind": "archival_order" if scenario in ("out_of_order", "delay") else "price_feed",
        "scheduled": len(availability), "clean": len(clean), "faulty": len(faulty), "paired": len(paired),
        "comparable": len(comparable), "shifted": shifted,
        "clean_only": len(clean.keys() - faulty.keys()), "faulty_only": len(faulty.keys() - clean.keys()),
        "withheld_held": sum(s == "held_price" for s in availability.values()),
        "withheld_features": sum(s == "missing_features" for s in availability.values()),
        "scored": len(scored),
        "clean_exceptions": sum(e < 0 for e in clean_errors),
        "faulty_exceptions": sum(e < 0 for e in faulty_errors),
        "clean_pinball_bp": clean_loss, "faulty_pinball_bp": faulty_loss,
        "pinball_change_bp": faulty_loss-clean_loss,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Release replay executable")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--out", type=Path, required=True, help="destination CSV")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="matched-feed-faults-") as temporary:
        work = Path(temporary)
        subprocess.run([
            sys.executable, str(ROOT / "data/tools/inject_faults.py"), "--only",
            ",".join(("everything", *INDIVIDUAL)), "--out", str(work / "feeds"),
        ], check=True)
        scenarios = {
            dataset: {
                "clean": ROOT / "data" / dataset / "prices_15m.csv",
                "combined": work / "feeds" / dataset / "everything" / "prices_15m.csv",
                **{name: work / "feeds" / dataset / name / "prices_15m.csv" for name in INDIVIDUAL},
            }
            for dataset in ("synthetic", "b3_real")
        }
        scenarios["synthetic"]["faulty_feed"] = ROOT / "data/synthetic/prices_15m_degraded.csv"
        series = {
            (dataset, scenario): {model: {} for model in MODELS}
            for dataset, feeds in scenarios.items() for scenario in feeds
        }
        availability = {key: {model: {} for model in MODELS} for key in series}
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = [
                pool.submit(replay, args.binary.resolve(), work, dataset, scenario, prices, row["ticker"])
                for dataset, feeds in scenarios.items()
                for scenario, prices in feeds.items()
                for row in read_csv(ROOT / "data" / dataset / "assets.csv")
            ]
            for future in futures:
                dataset, scenario, forecasts, opportunities = future.result()
                for model in MODELS:
                    series[dataset, scenario][model].update(forecasts[model])
                    availability[dataset, scenario][model].update(opportunities[model])
                print(f"{dataset}/{scenario}", flush=True)
    rows = [
        summarize(dataset, scenario, model, series[dataset, "clean"][model], series[dataset, scenario][model], availability[dataset, scenario][model])
        for dataset, feeds in scenarios.items()
        for scenario in feeds if scenario != "clean"
        for model in MODELS
    ]
    with args.out.open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    main()
