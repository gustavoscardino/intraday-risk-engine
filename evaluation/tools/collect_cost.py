"""Collect paired XPET3 timing runs, keeping the full panel of daily fits."""

import argparse
import random
from pathlib import Path
from tempfile import TemporaryDirectory

from check_replay import csv_values, replay, summarize_cost
from replay import read_csv, write_csv


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    rng = random.Random(2026)
    runs, daily, orders = [], [], []
    with TemporaryDirectory(prefix="paired-cost-") as tmp:
        for number in range(1, 42):
            order = "".join(rng.sample("0123", 4))
            run = replay(args.binary.resolve(), Path(tmp) / str(number), "XPET3",
                         "--benchmark-order", order)
            if not runs:
                reference = csv_values(run)
            elif csv_values(run) != reference:
                raise ValueError(f"Non-timing output changed in run {number}")
            runs.append(run)
            orders.append(order)
            for row in read_csv(run / "params_daily.csv"):
                daily.append(dict(run=number, effective_time=row["effective_time"],
                                  model=row["model"], fit_ms=row["fit_ms"]))
            print(f"Completed run {number} in order {order}", flush=True)
        timings = summarize_cost(runs)
        for row in timings:
            row["order"] = orders[row["run"] - 1]
        write_csv(args.out / "xpet3_cost.csv", timings)
        write_csv(args.out / "daily_cost.csv", daily)


if __name__ == "__main__":
    main()
