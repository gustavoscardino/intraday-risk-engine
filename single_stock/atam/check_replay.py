"""Rerun the single-stock ATAM checks for causality, repeatability, cost and shocks."""

import argparse
import csv
import math
import random
import subprocess
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
SYNTHETIC = ROOT / "data" / "synthetic"
CUTS = ("2026-06-09 12:00:00", "2026-07-16 17:00:00", "2026-08-24 10:15:00")
SHOCKS = (("XPET3", "2026-07-17 10:15:00"), ("XVAR3", "2026-08-21 13:15:00"))
MODELS = ("EWMA-N", "EWMA-t", "GARCH-t", "Realized-CAViaR")


def rows(path):
    with path.open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def epoch(stamp):
    # The CSV stores exchange-local wall-clock seconds without a timezone offset.
    return int(datetime.fromisoformat(stamp).replace(tzinfo=timezone.utc).timestamp())


def replay(binary, output, ticker="XPET3", *options):
    subprocess.run([
        str(binary), "--data", str(SYNTHETIC), "--ticker", ticker,
        "--window-days", "40", "--refit", "daily", "--diurnal", "on",
        "--confidence", ".99", "--exposure", "100000", "--out", str(output), *options,
    ], check=True, stdout=subprocess.DEVNULL)
    return output


def without_timing(row):
    return {key: value for key, value in row.items()
            if not key.endswith(("_us", "_ms", "_ns")) and key != "updates_per_second"}


def csv_values(run):
    return {file.name: [without_timing(row) for row in rows(file)] for file in sorted(run.glob("*.csv"))}


def rewrite_prices(source, output, cutoff, truncate):
    rng = random.Random(f"atam-c1-{cutoff}")
    log_scale = defaultdict(float)
    with source.open(newline="", encoding="utf-8") as stream, output.open("w", newline="", encoding="utf-8") as dest:
        reader = csv.DictReader(stream)
        writer = csv.DictWriter(dest, reader.fieldnames)
        writer.writeheader()
        for row in reader:
            if row["timestamp"] > cutoff:
                if truncate:
                    continue
                ticker = row["ticker"]
                log_scale[ticker] += rng.gauss(0, .005)
                scale = math.exp(log_scale[ticker])
                for column in ("open", "high", "low", "close"):
                    row[column] = f"{float(row[column]) * scale:.2f}"
            writer.writerow(row)


def forecast_rows(run):
    return {(int(row["forecast_time"]), row["model"]): row for row in rows(run / "forecasts.csv")}


def compare_prefix(reference, alternative, cutoff, truncate):
    outcomes = {"target_return", "realized_pnl", "exception", "evaluated"}
    base, test = forecast_rows(reference), forecast_rows(alternative)
    for key, row in base.items():
        if key[0] > cutoff:
            continue
        pending = int(row["target_time"]) > cutoff
        if key not in test and truncate and pending:
            continue
        columns = row.keys() - outcomes if pending else row.keys()
        if key not in test or any(row[col] != test[key][col] for col in columns):
            raise ValueError(f"Forecast changed at or before the cutoff: {key}")
    if any(key not in base for key in test if key[0] <= cutoff):
        raise ValueError("Alternative feed added a forecast at or before the cutoff")
    fits = lambda run: [without_timing(row) for row in rows(run / "params_daily.csv")
                        if int(row["effective_time"]) <= cutoff]
    if fits(reference) != fits(alternative):
        raise ValueError("Calibration changed at or before the cutoff")
    if not truncate and not any(base[key]["quantile"] != test[key]["quantile"]
                                for key in base.keys() & test.keys() if key[0] > cutoff):
        raise ValueError("Perturbation did not change later forecasts")


def shock_response(screened, unscreened, ticker, stamp):
    start = epoch(stamp)
    base, control = forecast_rows(screened), forecast_rows(unscreened)
    for model in MODELS:
        issued = min(time for time, name in base if time >= start and name == model)
        key = (issued, model)
        shock = (start, model)
        restored = next((minutes for minutes in range(0, 61, 15)
                         if (candidate := (start+60*minutes, model)) in base and candidate in control
                         and float(base[candidate]["var"]) >= .95*float(control[candidate]["var"])), "")
        yield dict(ticker=ticker, shock_time=stamp, model=model,
                   first_screened=datetime.fromtimestamp(issued, timezone.utc).strftime("%Y-%m-%d %H:%M:%S"),
                   delay_minutes=(issued-start)//60, issued_at_shock=int(shock in base),
                   shock_ratio=float(base[shock]["var"])/float(control[shock]["var"]) if shock in base else "",
                   first_issued_ratio=float(base[key]["var"])/float(control[key]["var"]),
                   restored_after_minutes=restored)


def write_csv(path, records):
    if path:
        with path.open("w", newline="", encoding="utf-8") as file:
            writer = csv.DictWriter(file, fieldnames=list(records[0]), lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Release replay executable")
    parser.add_argument("--timing-out", type=Path)
    parser.add_argument("--shocks-out", type=Path)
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

        timing=[]
        for model in MODELS:
            updates = [float(row["mean_ns"]) for run in runs for row in rows(run / "benchmark.csv")
                       if row["model"] == model]
            fits = [[float(row["fit_ms"]) for row in rows(run / "params_daily.csv") if row["model"] == model]
                    for run in runs]
            for i, (run, fit) in enumerate(zip(runs, fits), 1):
                benchmark = next(r for r in rows(run / "benchmark.csv") if r["model"] == model)
                timing.append(dict(run=i, model=model, **{k: benchmark[k] for k in
                                   ("mean_ns", "p50_ns", "p95_ns", "p99_ns", "state_bytes", "timed_updates", "batch_size")},
                                   fits=len(fit), median_fit_ms=median(fit), max_fit_ms=max(fit)))
            slowest = max(map(max, fits))
            print(f"NF3: {model}: {median(updates):.2f} ns/update, "
                  f"{median(map(median, fits)):.3f} ms median fit, {slowest:.3f} ms max fit.")
            if slowest > 1000:
                raise ValueError(f"{model} exceeded the 1000 ms fitting target")

        response=[]
        for ticker, stamp in SHOCKS:
            screened = runs[0] if ticker == "XPET3" else replay(binary, work / ticker, ticker)
            unscreened = replay(binary, work / "unscreened", ticker, "--no-jump-filter")
            for r in shock_response(screened, unscreened, ticker, stamp):
                response.append(r)
                print(f"NF5: {ticker} {r['model']}: first screened VaR at {r['first_screened']} "
                      f"({r['delay_minutes']} min delay), first-issued ratio {r['first_issued_ratio']:.3f}.")
                if r["model"] == "Realized-CAViaR" and r["first_issued_ratio"] < .95:
                    raise ValueError(f"The screened {ticker} VaR fell below the shock threshold")
        write_csv(args.timing_out, sorted(timing, key=lambda r: (r["run"], MODELS.index(r["model"]))))
        write_csv(args.shocks_out, response)


if __name__ == "__main__":
    main()
