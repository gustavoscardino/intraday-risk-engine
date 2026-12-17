"""Compare two native builds on identical feeds, excluding only measured durations and rates."""

import argparse
import csv
import re
import subprocess
import tempfile
from pathlib import Path

DATA = Path(__file__).resolve().parents[3] / "data"
CASES = {
    "daily": ("synthetic", "XPET3"),
    "degraded": ("synthetic", "XPET3", "--prices", DATA / "synthetic/prices_15m_degraded.csv"),
    "real": ("b3_real", "PETR4"),
    "unfiltered": ("b3_real", "PETR4", "--no-jump-filter"),
    "short": (
        "synthetic",
        "XVAR3",
        "--exposure",
        "-75000",
        "--confidence",
        ".95",
        "--refit",
        "once",
        "--lambda",
        ".94",
        "--diurnal",
        "off",
    ),
    "session": ("synthetic", "XVAR3", "--session-only", "--refit", "once"),
    "single": ("b3_real", "PETR4", "--caviar-only", "--refit", "once"),
}
TIMINGS = {"mean_ns", "p50_ns", "p95_ns", "p99_ns", "updates_per_second"}


def contents(path):
    if path.name == "report.txt":
        return re.sub(r"\b(" + "|".join(TIMINGS) + r")=[^ \n]+", r"\1", path.read_text())
    if path.name in {"benchmark.csv", "params_daily.csv"}:
        with path.open(newline="") as stream:
            header, *rows = csv.reader(stream)
        skip = TIMINGS if path.name == "benchmark.csv" else {"fit_ms"}
        for i, name in enumerate(header):
            if name in skip:
                for row in rows:
                    float(row[i])
                    row[i] = ""
        return header, rows
    return path.read_bytes()


def compare(reference, candidate, case, dataset, ticker, *options):
    with tempfile.TemporaryDirectory() as temp:
        before, after = Path(temp) / "before", Path(temp) / "after"
        for binary, output in [(reference, before), (candidate, after)]:
            subprocess.run(
                [binary, "--out", output, "--data", DATA / dataset, "--ticker", ticker, *options],
                check=True,
                stdout=subprocess.DEVNULL,
            )
        files = {p.name for p in before.iterdir()} | {p.name for p in after.iterdir()}
        for name in sorted(files):
            if contents(before / name) != contents(after / name):
                raise SystemExit(f"{case} differs in {name}")
        print(f"{case} matched ({len(files)} files)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    for case, params in CASES.items():
        compare(args.reference.resolve(), args.candidate.resolve(), case, *params)
