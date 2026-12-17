"""Shared settings and file handling for the single-stock experiments."""

import csv
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "data"
RESULTS = ROOT / "evaluation" / "results"
DATASETS = ("synthetic", "b3_real")
MODELS = ("EWMA-N", "EWMA-t", "GARCH-t", "Realized-CAViaR")
WINDOW = 40
CONFIDENCE = 0.99


def find_binary():
    build = ROOT / "build" / "engine"
    for name in ("realized_caviar.exe", "Release/realized_caviar.exe", "realized_caviar"):
        if (build / name).is_file():
            return build / name
    sys.exit("Build the replay first with engine/build.sh or engine/build.bat.")


def read_csv(path):
    with path.open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def write_csv(path, records):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=list(records[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(records)


def run_replay(binary, dataset, ticker, output, *options, confidence=CONFIDENCE):
    command = [
        binary,
        "--data",
        DATA / dataset,
        "--ticker",
        ticker,
        "--out",
        output,
        "--window-days",
        str(WINDOW),
        "--refit",
        "daily",
        "--diurnal",
        "on",
        "--confidence",
        str(confidence),
        "--exposure",
        "100000",
        *options,
    ]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode:
        raise RuntimeError(f"{dataset}/{ticker} ({output}): {result.stderr.strip()}")
    return output
