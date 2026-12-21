"""Paired bootstrap comparisons for XPET3 timings and combined feed faults."""

import argparse
import random
from bisect import bisect_right
from collections import Counter, defaultdict
from functools import lru_cache
from itertools import combinations
from pathlib import Path
from statistics import median

from compare_all import holm
from replay import DATASETS, MODELS, read_csv, write_csv

DRAWS = 10000


def bootstrap_indices(n, draws, width):
    """Circular blocks in observation order, with the last block truncated to length n."""
    if min(n, draws, width) < 1:
        raise ValueError("bootstrap requires observations, draws and a positive block width")
    rng = random.Random(2026)
    for _ in range(draws):
        indices = []
        while len(indices) < n:
            start = rng.randrange(n)
            indices.extend((start + j) % n for j in range(min(width, n - len(indices))))
        yield indices


def panel(rows, key, value):
    """Match models on run or session. Fail rather than discard a missing pair."""
    data = defaultdict(dict)
    for row in rows:
        unit = int(row[key])
        model = row["model"]
        if model in data[unit]:
            raise ValueError(f"Duplicate {key} {unit} for {model}")
        data[unit][model] = value(row)
    if not data or any(set(group) != set(MODELS) for group in data.values()):
        raise ValueError(f"Incomplete {key} panel")
    return [[data[u][m] for u in sorted(data)] for m in MODELS]


def compare(dataset, scenario, metric, values, statistic, width, draws=DRAWS):
    n = len(values[0])
    observed = [statistic(v, range(n)) for v in values]
    samples = [[] for _ in MODELS]
    for indices in bootstrap_indices(n, draws, width):
        for series, v in zip(samples, values):
            series.append(statistic(v, indices))

    rows = []
    for a, b in combinations(range(len(MODELS)), 2):
        delta = observed[a] - observed[b]
        diffs = sorted(x - y for x, y in zip(samples[a], samples[b]))
        # Centre the resampled gaps at zero for the two-sided null comparison.
        extreme = sum(abs(x - delta) >= abs(delta) for x in diffs)
        p = (1 + extreme) / (draws + 1)
        rows.append(dict(dataset=dataset, scenario=scenario, metric=metric,
                         model_a=MODELS[a], model_b=MODELS[b], units=n, block=width,
                         difference=delta, lower=diffs[int(.025 * draws)],
                         upper=diffs[int(.975 * draws)], p_value=p))
    for row, adjusted in zip(rows, holm([r["p_value"] for r in rows])):
        row["p_holm"] = adjusted
    return rows


def pooled_share(counts, indices):
    numerator = denominator = 0
    for i in indices:
        a, b = counts[i]
        numerator += a
        denominator += b
    return 100 * numerator / denominator


def fit_statistic(days, indices):
    # Recalculate each run's median on the same sampled dates, then take the
    # median across runs, exactly as for the published cost table.
    return median(median(run) for run in zip(*(days[i] for i in indices)))


def timing_results(folder):
    timings = read_csv(folder / "xpet3_cost.csv")
    updates = panel(timings, "run", lambda row: float(row["mean_ns"]))
    daily = defaultdict(list)
    for row in read_csv(folder / "daily_cost.csv"):
        daily[int(row["effective_time"])].append(row)
    if not daily:
        raise ValueError("No daily fits")
    runs = {int(r["run"]) for r in timings}
    dates = []
    for day in sorted(daily):
        if {int(r["run"]) for r in daily[day]} != runs:
            raise ValueError(f"Missing run on {day}")
        dates.append(panel(daily[day], "run", lambda row: float(row["fit_ms"])))
    fits = list(zip(*dates))
    expected = panel(timings, "run", lambda row: float(row["median_fit_ms"]))
    for days, reported in zip(fits, expected):
        if [median(run) for run in zip(*days)] != reported:
            raise ValueError("Daily fit times do not match the cost summary")
    results = compare("synthetic", "XPET3", "update_ns", updates,
                      lambda v, idx: median(v[i] for i in idx), 1)
    return results + compare("synthetic", "XPET3", "fit_ms", fits, fit_statistic, 5)


class SessionChanges:
    """Find pooled percentiles without sorting thousands of resampled forecasts per draw."""

    def __init__(self, days):
        self.days = [sorted(day) for day in days]
        self.values = sorted({x for day in days for x in day})
        self.counts = lru_cache(maxsize=4096)(self._counts)

    def __len__(self):
        return len(self.days)

    def _counts(self, i):
        return [bisect_right(day, self.values[i]) for day in self.days]

    def percentile(self, indices, percent):
        weights = list(Counter(indices).items())
        size = sum(len(self.days[i]) * w for i, w in weights)
        if not size:
            raise ValueError("No eligible forecast pairs in sample")

        def select(rank):
            lo, hi = 0, len(self.values) - 1
            while lo < hi:
                mid = (lo + hi) // 2
                counts = self.counts(mid)
                if sum(counts[i] * w for i, w in weights) > rank:
                    hi = mid
                else:
                    lo = mid + 1
            return self.values[lo]

        # Linear interpolation at (size - 1) * p, as in quantiles(method="inclusive").
        rank, fraction = divmod((size - 1) * percent, 100)
        left = select(rank)
        if not fraction:
            return left
        return (left * (100 - fraction) + select(rank + 1) * fraction) / 100


def day_changes(row):
    values = list(map(float, row["changes_pct"].split()))
    if len(values) != int(row["changed"]) or any(x <= 0 for x in values):
        raise ValueError("Wrong number of changes for day " + row["day"])
    return values


def feed_results(folder):
    daily = read_csv(folder / "daily_faults.csv")
    results = []
    for dataset in DATASETS:
        scenario = "combined"
        group = [r for r in daily if (r["dataset"], r["scenario"]) == (dataset, scenario)]
        frequencies = panel(group, "day", lambda r: (int(r["changed"]), int(r["eligible"])))
        results.extend(compare(dataset, scenario, "frequency_pp", frequencies, pooled_share, 5))
        changes = [SessionChanges(days) for days in panel(group, "day", day_changes)]
        for metric, pct in (("conditional_median_pp", 50), ("conditional_p95_pp", 95)):
            results.extend(compare(dataset, scenario, metric, changes,
                                   lambda v, idx: v.percentile(idx, pct), 5))
        counts = panel(group, "day", lambda r: (int(r["withheld"]), int(r["reference"])))
        results.extend(compare(dataset, scenario, "withheld_pp", counts, pooled_share, 5))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="input and output comparison directory")
    folder = parser.parse_args().folder
    write_csv(folder / "paired_inference.csv", timing_results(folder) + feed_results(folder))
