"""Replay the same single-stock feed faults with all four VaR models."""

import argparse
import math
import subprocess
import sys
from collections import defaultdict
from statistics import median, quantiles
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from replay import DATA, DATASETS, MODELS, ROOT, read_csv, run_replay, write_csv

INDIVIDUAL = (
    "missing_1pct",
    "halt",
    "truncated",
    "stale",
    "bad_ticks",
    "bad_values",
    "out_of_order",
    "delay",
)


def replay(binary, work, dataset, scenario, prices, ticker):
    output = work / "replay" / dataset / scenario / ticker
    run_replay(binary, dataset, ticker, output, "--prices", prices)
    forecasts = {model: {} for model in MODELS}
    for row in read_csv(output / "forecasts.csv"):
        key = (ticker, row["forecast_time"], row["target_time"])
        model = row["model"]
        prediction = float(row["var"])
        if key in forecasts[model] or not math.isfinite(prediction):
            raise ValueError(
                f"{dataset}/{scenario}/{ticker}: invalid or duplicate VaR for {model} at {key}"
            )
        forecasts[model][key] = (prediction, float(row["quantile"]), float(row["target_return"]))
    opportunities = {model: {} for model in MODELS}
    for row in read_csv(output / "availability.csv"):
        key = (ticker, row["forecast_time"], row["target_time"])
        opportunities[row["model"]][key] = row["status"]
    return dataset, scenario, forecasts, opportunities


def change_pct(reference, degraded):
    return 100 * abs(degraded - reference) / abs(reference)


def session_counts(dataset, scenario, model, clean, faulty, availability):
    """Preserve the NF4 denominators and all stocks together on each trading day."""
    days = defaultdict(lambda: dict(reference=0, withheld=0, eligible=0, changes=[]))
    for key in availability:
        day = days[int(key[1]) // 86400]
        if key in clean:
            day["reference"] += 1
            if key not in faulty:
                day["withheld"] += 1
            elif clean[key][0] != 0:
                day["eligible"] += 1
                if clean[key][0] != faulty[key][0]:
                    day["changes"].append(change_pct(clean[key][0], faulty[key][0]))
    for date, counts in sorted(days.items()):
        changes = sorted(counts["changes"])
        yield dict(dataset=dataset, scenario=scenario, model=model, day=date,
                   eligible=counts["eligible"], changed=len(changes),
                   changes_pct=" ".join(map(str, changes)),
                   withheld=counts["withheld"], reference=counts["reference"])


def summarize(dataset, scenario, model, clean, faulty, availability):
    paired = clean.keys() & faulty.keys()
    comparable = {key for key in paired if clean[key][0] != 0}
    changes = [change_pct(clean[key][0], faulty[key][0])
               for key in comparable if clean[key][0] != faulty[key][0]]
    scored = {key for key in paired if math.isfinite(clean[key][2])}
    clean_errors = [clean[key][2] - clean[key][1] for key in sorted(scored)]
    faulty_errors = [clean[key][2] - faulty[key][1] for key in sorted(scored)]

    def mean_pinball_bp(errors):
        return (
            1e4 * math.fsum(e * (0.01 - (e < 0)) for e in errors) / len(errors) if errors else math.nan
        )

    clean_loss, faulty_loss = map(mean_pinball_bp, (clean_errors, faulty_errors))
    return {
        "dataset": dataset,
        "scenario": scenario,
        "model": model,
        "kind": "arrival_time" if scenario in ("out_of_order", "delay") else "price_feed",
        "scheduled": len(availability),
        "clean": len(clean),
        "faulty": len(faulty),
        "paired": len(paired),
        "comparable": len(comparable),
        "changed": len(changes),
        "frequency_pct": 100 * len(changes) / len(comparable) if comparable else math.nan,
        "withheld_pct": 100 * len(clean.keys() - faulty.keys()) / len(clean) if clean else math.nan,
        "conditional_median_pct": median(changes) if changes else math.nan,
        "conditional_p95_pct": quantiles(changes, n=20, method="inclusive")[-1] if len(changes) > 1
                          else (changes[0] if changes else math.nan),
        "clean_only": len(clean.keys() - faulty.keys()),
        "faulty_only": len(faulty.keys() - clean.keys()),
        "withheld_held": sum(s == "held_price" for s in availability.values()),
        "withheld_features": sum(s == "missing_features" for s in availability.values()),
        "scored": len(scored),
        "clean_exceptions": sum(e < 0 for e in clean_errors),
        "faulty_exceptions": sum(e < 0 for e in faulty_errors),
        "clean_pinball_bp": clean_loss,
        "faulty_pinball_bp": faulty_loss,
        "pinball_change_bp": faulty_loss - clean_loss,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Release replay executable")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--out", type=Path, required=True, help="destination CSV")
    parser.add_argument("--benchmarks-only", action="store_true",
                        help="run only the combined scenario for paired inference")
    args = parser.parse_args()
    individual = () if args.benchmarks_only else INDIVIDUAL
    with TemporaryDirectory(prefix="matched-feed-faults-") as temporary:
        work = Path(temporary)
        subprocess.run(
            [
                sys.executable,
                str(ROOT / "data/tools/inject_faults.py"),
                "--only",
                ",".join(("everything", *individual)),
                "--out",
                str(work / "feeds"),
            ],
            check=True,
        )
        scenarios = {
            dataset: {
                "clean": DATA / dataset / "prices_15m.csv",
                "combined": work / "feeds" / dataset / "everything" / "prices_15m.csv",
                **{name: work / "feeds" / dataset / name / "prices_15m.csv" for name in individual},
            }
            for dataset in DATASETS
        }
        series = {
            (dataset, scenario): {model: {} for model in MODELS}
            for dataset, feeds in scenarios.items()
            for scenario in feeds
        }
        availability = {key: {model: {} for model in MODELS} for key in series}
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = [
                pool.submit(
                    replay, args.binary.resolve(), work, dataset, scenario, prices, row["ticker"]
                )
                for dataset, feeds in scenarios.items()
                for scenario, prices in feeds.items()
                for row in read_csv(DATA / dataset / "assets.csv")
            ]
            for future in futures:
                dataset, scenario, forecasts, opportunities = future.result()
                for model in MODELS:
                    series[dataset, scenario][model].update(forecasts[model])
                    availability[dataset, scenario][model].update(opportunities[model])
                print(f"{dataset}/{scenario}", flush=True)
    rows = [
        summarize(
            dataset,
            scenario,
            model,
            series[dataset, "clean"][model],
            series[dataset, scenario][model],
            availability[dataset, scenario][model],
        )
        for dataset, feeds in scenarios.items()
        for scenario in feeds
        if scenario != "clean"
        for model in MODELS
    ]
    daily = []
    for row in rows:
        dataset, scenario, model = row["dataset"], row["scenario"], row["model"]
        if scenario != "combined":
            continue
        counts = list(session_counts(dataset, scenario, model, series[dataset, "clean"][model],
                                     series[dataset, scenario][model], availability[dataset, scenario][model]))
        totals = [sum(d[k] for d in counts) for k in ("eligible", "changed", "withheld", "reference")]
        if totals != [row["comparable"], row["changed"], row["clean_only"], row["clean"]]:
            raise ValueError(f"Daily counts disagree with totals for {dataset}/{scenario}/{model}")
        daily.extend(counts)
    write_csv(args.out, rows)
    write_csv(args.out.with_name("daily_faults.csv"), daily)


if __name__ == "__main__":
    main()
