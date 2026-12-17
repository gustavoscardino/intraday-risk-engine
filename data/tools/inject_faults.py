"""Generate one reproducible feed per dataset and fault scenario.

Each output folder contains assets.csv, prices_15m.csv in arrival order and
faults.csv with the affected timestamps, tickers and fault descriptions.
Use --list for the available scenarios.
"""

import argparse
import csv
import math
import random
import shutil
import sys
from collections import defaultdict
from dataclasses import dataclass
from datetime import datetime, timedelta
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path

DATA = Path(__file__).resolve().parents[1]
T, TK, O, H, L, C, V = range(7)  # columns of prices_15m.csv


@dataclass
class Feed:
    """The rows of prices_15m.csv in arrival order (lists of strings) and the truth being written."""

    rows: list
    rng: random.Random
    truth: list

    def mark(self, fault, row, detail=""):
        self.truth.append((fault, row[T], row[TK], detail))

    def sessions(self):
        return sorted({r[T][:10] for r in self.rows})

    def tickers(self):
        return sorted({r[TK] for r in self.rows})


def num(x):
    """A price or volume written back with the precision of the source file."""
    if math.isnan(x):
        return ""
    return f"{x:.4f}".rstrip("0").rstrip(".") or "0"


def pick(rng, items, k):
    return sorted(rng.sample(list(items), min(k, len(items))))


# ----------------------------------------------------------------------------- faults
# Each fault edits feed.rows in place and records what it did in feed.truth.


def missing(rate):
    def apply(f):
        kept = []
        for r in f.rows:
            if f.rng.random() < rate:
                f.mark("MISSING", r)
            else:
                kept.append(r)
        f.rows[:] = kept

    return apply


def halt(f, episodes=3):
    """A stock does not trade for a whole session (no rows)."""
    hit = {(d, f.rng.choice(f.tickers())) for d in pick(f.rng, f.sessions()[5:], episodes)}
    kept = []
    for r in f.rows:
        if (r[T][:10], r[TK]) in hit:
            f.mark("HALT", r)
        else:
            kept.append(r)
    f.rows[:] = kept


def duplicates(rate):
    def apply(f):
        out = []
        for r in f.rows:
            out.append(r)
            if f.rng.random() < rate:
                out.append(list(r))
                f.mark("DUPLICATE", r)
        f.rows[:] = out

    return apply


def out_of_order(rate, reach=20):
    """A row arrives up to `reach` rows (about a bar) after rows of later bars."""

    def apply(f):
        rows, moved = f.rows, set()
        for i in range(len(rows) - reach):
            if f.rng.random() < rate and id(rows[i]) not in moved:
                j = i + f.rng.randint(1, reach)
                if rows[j][T] > rows[i][T]:
                    f.mark("OUT_OF_ORDER", rows[i], f"after {rows[j][T]}")
                    moved.add(id(rows[i]))
                    rows.insert(j, rows.pop(i))
                    # the rows it now arrives after stay where they are, so the truth holds
                    moved.update(id(r) for r in rows[i:j])

    return apply


def delay(rate, bars=(2, 4)):
    """A row arrives 2-4 bars late (after the feed has moved past its bar)."""

    def apply(f):
        times = sorted({r[T] for r in f.rows})
        index = {t: k for k, t in enumerate(times)}
        late = []
        kept = []
        for r in f.rows:
            k = index[r[T]] + f.rng.randint(*bars)
            if f.rng.random() < rate and k < len(times) and times[k][:10] == r[T][:10]:
                late.append((times[k], r))
                f.mark("DELAY", r, f"arrives with {times[k]}")
            else:
                kept.append(r)
        for when, r in late:  # after the last row of the bar it arrives with
            at = max(i for i, x in enumerate(kept) if x[T] == when) + 1
            kept.insert(at, r)
        f.rows[:] = kept

    return apply


def stale(f, episodes=3, length=10):
    """A stock's quote freezes: open = high = low = close = last close, volume 0, for `length` bars."""
    by_stock = defaultdict(list)
    for r in f.rows:
        by_stock[r[TK]].append(r)
    for tk in pick(f.rng, f.tickers(), episodes):
        rows = by_stock[tk]
        day = f.rng.choice(f.sessions()[5:])
        idx = [i for i, r in enumerate(rows) if r[T][:10] == day]
        if len(idx) < length + 2:
            continue
        start = idx[1]
        frozen = rows[start - 1][C]
        for r in rows[start : start + length]:
            r[O] = r[H] = r[L] = r[C] = frozen
            r[V] = "0"
            f.mark("STALE", r, f"price frozen at {frozen}")


def bad_ticks(f, count=10, size=(0.05, 0.10)):
    """A single wrong close (5-10% off), the next bar is right again."""
    for r in pick(f.rng, range(len(f.rows)), count):
        r = f.rows[r]
        m = 1 + f.rng.choice((-1, 1)) * f.rng.uniform(*size)
        close = float(r[C]) * m
        r[C] = num(close)
        r[H] = num(max(float(r[H]), close))
        r[L] = num(min(float(r[L]), close))
        f.mark("BAD_TICK", r, f"close x {m:.3f}")


def truncated(f, episodes=3, hours=2):
    """The feed stops `hours` before the close (every stock) on some sessions."""
    for day in pick(f.rng, f.sessions()[5:], episodes):
        last = max(r[T] for r in f.rows if r[T][:10] == day)
        cut = (datetime.strptime(last, "%Y-%m-%d %H:%M:%S") - timedelta(hours=hours)).strftime(
            "%Y-%m-%d %H:%M:%S"
        )
        for r in f.rows:
            if r[T][:10] == day and r[T] > cut:
                f.mark("TRUNCATED", r)
        f.rows[:] = [r for r in f.rows if not (r[T][:10] == day and r[T] > cut)]


def clock_shift(f, minutes=60):
    """One session stamped `minutes` late (a time-zone or daylight-saving error in the feed)."""
    day = f.rng.choice(f.sessions()[5:])
    for r in f.rows:
        if r[T][:10] == day:
            f.mark("CLOCK_SHIFT", r, f"stamped {minutes:+d} min")
            r[T] = (datetime.strptime(r[T], "%Y-%m-%d %H:%M:%S") + timedelta(minutes=minutes)).strftime(
                "%Y-%m-%d %H:%M:%S"
            )


def bad_values(rate):
    """Corrupt rows: zero, negative or empty close, or a non-numeric volume."""

    def apply(f):
        for r in f.rows:
            if f.rng.random() < rate:
                kind = f.rng.choice(("zero", "negative", "empty", "text"))
                if kind == "zero":
                    r[C] = "0"
                elif kind == "negative":
                    r[C] = "-" + r[C]
                elif kind == "empty":
                    r[C] = ""
                else:
                    r[V] = "n/a"
                f.mark("BAD_VALUE", r, kind)

    return apply


def unadjusted_split(f):
    """A 2-for-1 split not adjusted in the feed: one stock's prices halve from a session's open on. The
    -50% jump falls in the overnight gap (intraday returns do not see it); the stock's value halves."""
    tk = f.rng.choice(f.tickers())
    sessions = f.sessions()
    day = sessions[len(sessions) // 2]
    first = True
    for r in f.rows:
        if r[TK] == tk and r[T][:10] >= day:
            for k in (O, H, L, C):
                r[k] = num(float(r[k]) / 2)
            r[V] = num(float(r[V]) * 2)
            if first:
                f.mark("UNADJUSTED_SPLIT", r, "prices halved from here on")
                first = False


def late_listing(f, share=0.25):
    """A stock only starts trading after the first quarter of the sessions."""
    tk = f.rng.choice(f.tickers())
    sessions = f.sessions()
    start = sessions[int(len(sessions) * share)]
    for r in f.rows:
        if r[TK] == tk and r[T][:10] < start:
            f.mark("NOT_LISTED", r)
    f.rows[:] = [r for r in f.rows if not (r[TK] == tk and r[T][:10] < start)]


def fixed_b3_feed(f):
    """Adapt generate_synthetic.cpp::degrade to the historical archive."""
    days = f.sessions()

    # Map zero-based session indices between the endpoints of the two archives.
    def date(day):
        return days[round(day * (len(days) - 1) / 149)]

    ticks = {
        (date(88), "13:45", "PETR4"): "1.07",
        (date(102), "11:30", "ITUB4"): "0.93",
        (date(140), "15:15", "WEGE3"): "1.10",
    }
    freeze_day = date(130)
    frozen = None
    frozen_bars = 0
    out = []
    for row in f.rows:
        day, time = row[T][:10], row[T][11:16]
        if day == freeze_day and row[TK] == "ABEV3":
            if time == "12:00":
                frozen = row[C]
            elif "12:15" <= time <= "14:30":
                if not frozen:
                    raise ValueError("Missing ABEV3 reference close for the freeze")
                row[O] = row[H] = row[L] = row[C] = frozen
                row[V] = "0"
                frozen_bars += 1
                f.mark("STALE", row, f"price frozen at {frozen}")
        factor = ticks.pop((day, time, row[TK]), None)
        if factor:
            price = (Decimal(row[C]) * Decimal(factor)).quantize(Decimal("0.01"), ROUND_HALF_UP)
            row[C] = str(price)
            row[H] = str(max(Decimal(row[H]), price))
            row[L] = str(min(Decimal(row[L]), price))
            f.mark("BAD_TICK", row, f"close x {factor}")
        if f.rng.random() < 0.004:
            f.mark("MISSING", row)
            continue
        out.append(row)
        if f.rng.random() < 0.003:
            out.append(list(row))
            f.mark("DUPLICATE", row)
    if ticks or frozen_bars != 10:
        raise ValueError("Incomplete fixed B3 fault schedule")
    width = len(f.tickers())
    for i in range(1, len(out) - width):
        if f.rng.random() < 0.002:
            f.mark("OUT_OF_ORDER", out[i], f"swapped with {out[i + width][T]} {out[i + width][TK]}")
            out[i], out[i + width] = out[i + width], out[i]
    f.rows = out


SCENARIOS = {
    "faulty_feed": ([fixed_b3_feed], "fixed degraded feed (B3 only, simulation already archived)"),
    "missing_1pct": ([missing(0.01)], "1% of the rows missing at random"),
    "missing_5pct": ([missing(0.05)], "5% of the rows missing at random"),
    "missing_20pct": ([missing(0.20)], "20% of the rows missing at random"),
    "halt": ([halt], "a stock without any row for a whole session (3 times)"),
    "duplicates": ([duplicates(0.02)], "2% of the rows delivered twice"),
    "out_of_order": (
        [out_of_order(0.01)],
        "about 0.6% of the rows delivered after rows of the next bar",
    ),
    "delay": ([delay(0.005)], "0.5% of the rows delivered 2-4 bars late"),
    "stale": ([stale], "a frozen quote (volume 0) for 10 bars, 3 times"),
    "bad_ticks": ([bad_ticks], "10 single wrong closes, 5-10% off"),
    "truncated": ([truncated], "the feed stops 2 hours before the close on 3 sessions"),
    "clock_shift": ([clock_shift], "one session stamped 1 hour late"),
    "bad_values": (
        [bad_values(0.005)],
        "0.5% of the rows with a zero, negative, empty or non-numeric field",
    ),
    "unadjusted_split": (
        [unadjusted_split],
        "a 2-for-1 split not adjusted: one stock's prices halve from a session's open on",
    ),
    "late_listing": ([late_listing], "a stock absent from the first quarter of the sessions"),
    "everything": (
        [
            missing(0.01),
            halt,
            truncated,
            stale,
            bad_ticks,
            bad_values(0.002),
            duplicates(0.005),
            out_of_order(0.003),
            delay(0.002),
        ],
        "moderate doses of every recoverable fault together",
    ),
}


def build(dataset, name, out_root):
    steps, description = SCENARIOS[name]
    src = DATA / dataset
    with open(src / "prices_15m.csv", newline="", encoding="utf-8") as fh:
        reader = csv.reader(fh)
        header = next(reader)
        rows = list(reader)
    seed = sum(ord(c) * 31**i for i, c in enumerate(f"{dataset}/{name}")) % 2**32
    feed = Feed(rows, random.Random(seed), [])
    for step in steps:
        step(feed)
    out = out_root / dataset / name
    out.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src / "assets.csv", out / "assets.csv")
    with open(out / "prices_15m.csv", "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh, lineterminator="\n")
        w.writerow(header)
        w.writerows(feed.rows)
    with open(out / "faults.csv", "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh, lineterminator="\n")
        w.writerow(["fault", "timestamp", "ticker", "detail"])
        w.writerows(sorted(feed.truth, key=lambda x: (x[1], x[2], x[0])))
    counts = defaultdict(int)
    for fault, *_ in feed.truth:
        counts[fault] += 1
    print(
        f"  {dataset}/{name:17} {', '.join(f'{k} {v}' for k, v in sorted(counts.items()))}  ({description})"
    )
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument(
        "--data", default="synthetic,b3_real", help="datasets of data/ to degrade (comma-separated)"
    )
    ap.add_argument("--out", type=Path, default=DATA / "faults")
    ap.add_argument("--only", help="scenarios to build (comma-separated; default: all)")
    ap.add_argument("--list", action="store_true", help="list the scenarios and exit")
    args = ap.parse_args()
    if args.list:
        for name, (_, description) in SCENARIOS.items():
            print(f"{name:17} {description}")
        return
    names = args.only.split(",") if args.only else list(SCENARIOS)
    datasets = args.data.split(",")
    if args.only and "faulty_feed" in names and "b3_real" not in datasets:
        sys.exit("Use data/synthetic/prices_15m_degraded.csv for the fixed simulated feed")
    unknown = [n for n in names if n not in SCENARIOS]
    if unknown:
        sys.exit(f"unknown scenario(s): {', '.join(unknown)}; see --list")
    for dataset in datasets:
        for name in names:
            if name == "faulty_feed" and dataset != "b3_real":
                continue
            build(dataset, name, args.out)
    print(f"written to {args.out.resolve()}")


if __name__ == "__main__":
    main()
