"""Rerun the single-stock ATAM checks for causality, repeatability and cost."""

import argparse
import csv
import math
import random
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory

from replay import DATA, MODELS, read_csv, run_replay, write_csv

SYNTHETIC = DATA / "synthetic"
CUTS = ("2026-06-09 12:00:00", "2026-07-16 17:00:00", "2026-08-24 10:15:00")


def epoch(stamp):
    # The CSV stores exchange-local wall-clock seconds without a timezone offset.
    return int(datetime.fromisoformat(stamp).replace(tzinfo=timezone.utc).timestamp())


def replay(binary, output, ticker="XPET3", *options):
    return run_replay(binary, "synthetic", ticker, output, *options)


def without_timing(row):
    return {
        key: value
        for key, value in row.items()
        if not key.endswith(("_us", "_ms", "_ns")) and key != "updates_per_second"
    }


def csv_values(run):
    return {
        file.name: [without_timing(row) for row in read_csv(file)] for file in sorted(run.glob("*.csv"))
    }


def rewrite_prices(source, output, cutoff, truncate):
    rng = random.Random(f"atam-c1-{cutoff}")
    log_scale = defaultdict(float)
    with (
        source.open(newline="", encoding="utf-8") as stream,
        output.open("w", newline="", encoding="utf-8") as dest,
    ):
        reader = csv.DictReader(stream)
        writer = csv.DictWriter(dest, reader.fieldnames)
        writer.writeheader()
        for row in reader:
            if row["timestamp"] > cutoff:
                if truncate:
                    continue
                ticker = row["ticker"]
                log_scale[ticker] += rng.gauss(0, 0.005)
                scale = math.exp(log_scale[ticker])
                for column in ("open", "high", "low", "close"):
                    row[column] = f"{float(row[column]) * scale:.2f}"
            writer.writerow(row)


def forecast_rows(run):
    return {(int(row["forecast_time"]), row["model"]): row for row in read_csv(run / "forecasts.csv")}


def compare_prefix(reference, alternative, cutoff, truncate):
    outcomes = {"target_return", "realized_pnl", "exception", "evaluated"}
    base, test = forecast_rows(reference), forecast_rows(alternative)
    for key, row in base.items():
        if key[0] > cutoff:
            continue
        pending = int(row["target_time"]) > cutoff
        columns = row.keys() - outcomes if pending else row.keys()
        if key not in test or any(row[col] != test[key][col] for col in columns):
            raise ValueError(f"Forecast changed at or before the cutoff: {key}")
    if any(key not in base for key in test if key[0] <= cutoff):
        raise ValueError("Alternative feed added a forecast at or before the cutoff")

    def fits(run):
        return [
            without_timing(row)
            for row in read_csv(run / "params_daily.csv")
            if int(row["effective_time"]) <= cutoff
        ]

    if fits(reference) != fits(alternative):
        raise ValueError("Calibration changed at or before the cutoff")
    if not truncate and not any(
        base[key]["quantile"] != test[key]["quantile"]
        for key in base.keys() & test.keys()
        if key[0] > cutoff
    ):
        raise ValueError("Perturbation did not change later forecasts")


def summarize_cost(runs):
    fields = ("mean_ns", "p50_ns", "p95_ns", "p99_ns", "state_bytes", "timed_updates", "batch_size")
    timing = []
    for i, run in enumerate(runs, 1):
        benchmarks = {row["model"]: row for row in read_csv(run / "benchmark.csv")}
        fits = defaultdict(list)
        for row in read_csv(run / "params_daily.csv"):
            fits[row["model"]].append(float(row["fit_ms"]))
        for model in MODELS:
            times = fits[model]
            timing.append(
                dict(
                    run=i,
                    model=model,
                    **{k: benchmarks[model][k] for k in fields},
                    fits=len(times),
                    median_fit_ms=median(times),
                    max_fit_ms=max(times),
                )
            )

    for model in MODELS:
        rows = [row for row in timing if row["model"] == model]
        update = median(float(row["mean_ns"]) for row in rows)
        fit = median(row["median_fit_ms"] for row in rows)
        slowest = max(row["max_fit_ms"] for row in rows)
        print(
            f"NF3: {model}: {update:.2f} ns/update, {fit:.3f} ms median fit, {slowest:.3f} ms max fit."
        )
        if slowest > 1000:
            raise ValueError(f"{model} exceeded the 1000 ms fitting target")
    return timing


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Release replay executable")
    parser.add_argument("--timing-out", type=Path)

    args = parser.parse_args()
    binary = args.binary.resolve()
    with TemporaryDirectory(prefix="single-stock-atam-") as directory:
        work = Path(directory)
        runs = [replay(binary, work / f"repeat{i}") for i in range(3)]
        reference = csv_values(runs[0])
        if any(csv_values(run) != reference for run in runs[1:]):
            raise ValueError("Repeat runs differ outside timing fields")
        print("NF2: all non-timing CSV fields match across three XPET3 runs.")

        for cutoff in CUTS:
            for mode in ("perturbation", "truncation"):
                prices = work / "prices.csv"
                truncate = mode == "truncation"
                rewrite_prices(SYNTHETIC / "prices_15m.csv", prices, cutoff, truncate)
                test = replay(binary, work / "alternative", "XPET3", "--prices", str(prices))
                compare_prefix(runs[0], test, epoch(cutoff), truncate)
            print(f"NF1: {cutoff}: perturbation and truncation pass.")

        timing = summarize_cost(runs)

        if args.timing_out:
            write_csv(args.timing_out, timing)


if __name__ == "__main__":
    main()
