"""Compare all stocks under the full-session and session-only replay schedules."""

import argparse
import concurrent.futures
import itertools
import math
import os
import platform
import random
import statistics
import subprocess
from collections import defaultdict
from pathlib import Path

from replay import (
    CONFIDENCE,
    DATA,
    DATASETS,
    MODELS,
    RESULTS,
    ROOT,
    WINDOW,
    find_binary,
    read_csv,
    run_replay,
    write_csv,
)

# The published accuracy tables list Realized-CAViaR first.
ORDER = (MODELS[-1], *MODELS[:-1])


def norm_sf(z):
    return 0.5 * math.erfc(z / math.sqrt(2))


def diebold_mariano(d):
    """DM test of mean(d) = 0 with a Newey-West long-run variance (Bartlett weights).

    d: loss differentials in time order. Returns (n, mean, stat, two-sided p). Targets are
    one step ahead and non-overlapping, so the lag only guards against residual autocorrelation."""
    n = len(d)
    if n < 10:
        return n, float("nan"), float("nan"), float("nan")
    mean = sum(d) / n
    c = [x - mean for x in d]
    lags = int(4 * (n / 100) ** (2 / 9))
    lrv = sum(x * x for x in c) / n
    for k in range(1, lags + 1):
        gamma = sum(c[t] * c[t - k] for t in range(k, n)) / n
        lrv += 2 * (1 - k / (lags + 1)) * gamma
    if not lrv > 0:
        return n, mean, float("nan"), float("nan")
    stat = mean / math.sqrt(lrv / n)
    return n, mean, stat, 2 * norm_sf(abs(stat))


def holm(p_values):
    """Holm step-down adjusted p-values (family-wise error rate), in the input order. NaN stays NaN
    and does not count in the family size."""
    finite = sorted((p, i) for i, p in enumerate(p_values) if not math.isnan(p))
    adjusted = [float("nan")] * len(p_values)
    running = 0.0
    for rank, (p, i) in enumerate(finite):
        running = max(running, min(1.0, (len(finite) - rank) * p))
        adjusted[i] = running
    return adjusted


def opening(target):
    """Targets are bar closes in the exchange clock, encoded as epoch seconds."""
    return (target - 900) % 86400 < 11 * 3600


def forecast_errors(path):
    errors = defaultdict(dict)
    for row in read_csv(path / "forecasts.csv"):
        if row["evaluated"] == "1":
            errors[row["model"]][int(row["target_time"])] = float(row["target_return"]) - float(
                row["quantile"]
            )
    return errors


def loss(error, tau):
    return error * (tau - (error < 0))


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


def session_bootstrap(blocks, draws=10000, width=5):
    """Circular moving-block bootstrap of session totals. Stocks and bars stay together."""
    sims = []
    for indices in bootstrap_indices(len(blocks), draws, width):
        sims.append(sum(blocks[i][0] for i in indices) / sum(blocks[i][1] for i in indices))
    sims.sort()
    return sims[int(draws * 0.025)], sims[int(draws * 0.975)]


def run_stock(binary, dataset, ticker, confidence, raw_root):
    output = raw_root / dataset / ticker
    reference = output.with_name(ticker + "-session-only")
    for path, flags in ((output, ()), (reference, ("--session-only",))):
        run_replay(binary, dataset, ticker, path, "--no-jump-filter", *flags, confidence=confidence)
    return dataset, ticker, output, reference


def run_stocks(datasets, confidence, workers):
    binary = find_binary()
    jobs = [(ds, row["ticker"]) for ds in datasets for row in read_csv(DATA / ds / "assets.csv")]
    print(f"{len(jobs)} stocks, {WINDOW} sessions, {workers} workers")
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        futures = [
            pool.submit(run_stock, binary, ds, ticker, confidence, RESULTS / "raw")
            for ds, ticker in jobs
        ]
        for future in futures:
            result = future.result()
            print(f"  {result[0]:9} {result[1]}")
            yield result


def collect_results(runs, tau):
    by_stock, by_hour, losses, latency = [], defaultdict(lambda: [0, 0]), {}, defaultdict(list)
    period_errors = defaultdict(list)
    period_issuance = defaultdict(lambda: [0, 0])
    primary_daily = defaultdict(lambda: [0, 0])
    for ds, ticker, out, reference_dir in runs:
        summaries = read_csv(out / "backtest_summary.csv")
        for r in summaries:
            by_stock.append({"dataset": ds, "ticker": ticker, **r})
        for r in read_csv(out / "backtest_by_hour.csv"):
            acc = by_hour[(ds, r["model"], int(r["hour"]))]
            acc[0] += int(r["n"])
            acc[1] += int(r["exceptions"])
        for r in read_csv(out / "benchmark.csv"):
            latency[(ds, r["model"])].append((float(r["mean_ns"]), int(r["state_bytes"])))
        current, reference = forecast_errors(out), forecast_errors(reference_dir)
        series = {m: {t: loss(e, tau) for t, e in errors.items()} for m, errors in current.items()}
        losses[(ds, ticker)] = series
        common = set.intersection(*(set(current[m]) for m in ORDER))
        if any(set(current[m]) != common for m in ORDER):
            raise ValueError(f"{ds} {ticker}: evaluated targets differ across models")
        overlap = common & set.intersection(*(set(reference[m]) for m in ORDER))
        selections = {
            "full": sorted(common),
            "opening": sorted(t for t in common if opening(t)),
            "post_opening": sorted(t for t in common if not opening(t)),
            "post_opening_matched": sorted(t for t in overlap if not opening(t)),
        }
        for m in ORDER:
            for period, timestamps in selections.items():
                period_errors[ds, period, "full_session", m].extend(current[m][t] for t in timestamps)
            period_errors[ds, "post_opening_matched", "session_only", m].extend(
                reference[m][t] for t in selections["post_opening_matched"]
            )
        for row in read_csv(out / "availability.csv"):
            periods = ["full", "opening" if opening(int(row["target_time"])) else "post_opening"]
            for period in periods:
                count = period_issuance[ds, period, row["model"]]
                count[0] += 1
                count[1] += row["status"] == "issued"
        if ds == "b3_real":
            for t in common:
                day = primary_daily[t // 86400]
                day[0] += series["Realized-CAViaR"][t] - series["GARCH-t"][t]
                day[1] += 1
        for r in summaries:  # sanity: same loss as the engine reports
            s = series[r["model"]]
            if not math.isclose(sum(s.values()) / len(s), float(r["mean_pinball"]), rel_tol=1e-9):
                raise ValueError(f"{ds} {ticker}: loss differs from the engine for {r['model']}")

    hours = [
        {"dataset": ds, "model": model, "hour": hour, "n": n, "exceptions": hits, "rate": hits / n}
        for (ds, model, hour), (n, hits) in sorted(by_hour.items())
    ]
    return by_stock, hours, losses, latency, period_errors, period_issuance, primary_daily


def summarize(datasets, by_stock, latency, tau):
    summary = []
    for ds in datasets:
        rows = [r for r in by_stock if r["dataset"] == ds]
        best = defaultdict(int)
        for ticker in {r["ticker"] for r in rows}:
            stock = [r for r in rows if r["ticker"] == ticker]
            best[min(stock, key=lambda r: float(r["mean_pinball"]))["model"]] += 1
        for m in ORDER:
            mr = [r for r in rows if r["model"] == m]
            n = sum(int(r["n"]) for r in mr)
            exc = sum(int(r["exceptions"]) for r in mr)
            lat = sorted(x[0] for x in latency[(ds, m)])
            summary.append(
                {
                    "dataset": ds,
                    "model": m,
                    "stocks": len(mr),
                    "n": n,
                    "exceptions": exc,
                    "rate": exc / n,
                    "expected_rate": tau,
                    "kupiec_rejections": sum(float(r["kupiec_p"]) < 0.05 for r in mr),
                    "cc_rejections": sum(float(r["conditional_coverage_p"]) < 0.05 for r in mr),
                    "mean_pinball": sum(float(r["mean_pinball"]) for r in mr) / len(mr),
                    "lowest_pinball_stocks": best[m],
                    "median_latency_ns": lat[len(lat) // 2],
                    "state_bytes": latency[(ds, m)][0][1],
                }
            )

    return summary


def compare_losses(datasets, losses):
    # ---- Diebold-Mariano on the pinball loss: per stock and pooled (cross-sectional mean)
    dm_rows = []
    for ds in datasets:
        tickers = sorted(t for d, t in losses if d == ds)
        for a, b in itertools.combinations(ORDER, 2):
            pooled = defaultdict(list)
            for t in tickers:
                la, lb = losses[(ds, t)][a], losses[(ds, t)][b]
                times = sorted(set(la) & set(lb))
                d = [la[x] - lb[x] for x in times]
                for x in times:
                    pooled[x].append(la[x] - lb[x])
                n, mean, stat, p = diebold_mariano(d)
                dm_rows.append(
                    {
                        "dataset": ds,
                        "scope": t,
                        "model_a": a,
                        "model_b": b,
                        "n": n,
                        "mean_loss_diff": mean,
                        "dm_stat": stat,
                        "p_value": p,
                    }
                )
            d = [sum(v) / len(v) for _, v in sorted(pooled.items())]
            n, mean, stat, p = diebold_mariano(d)
            dm_rows.append(
                {
                    "dataset": ds,
                    "scope": "pooled",
                    "model_a": a,
                    "model_b": b,
                    "n": n,
                    "mean_loss_diff": mean,
                    "dm_stat": stat,
                    "p_value": p,
                }
            )

    # ---- Holm correction for multiple comparisons. Families: per dataset, the pooled tests of
    # every pair of models; per dataset and pair, the tests of every stock.
    families = defaultdict(list)
    for r in dm_rows:
        key = (
            (r["dataset"], "pooled")
            if r["scope"] == "pooled"
            else (r["dataset"], r["model_a"], r["model_b"])
        )
        families[key].append(r)
    for rows in families.values():
        for r, p in zip(rows, holm([r["p_value"] for r in rows])):
            r["p_holm"] = p

    return dm_rows


def summarize_periods(period_errors, period_issuance, tau):
    periods = []
    for (ds, period, version, model), errors in period_errors.items():
        if not errors:
            continue
        issued = period_issuance.get((ds, period, model)) if version == "full_session" else None
        hits = sum(error < 0 for error in errors)
        periods.append(
            {
                "dataset": ds,
                "period": period,
                "version": version,
                "model": model,
                "scheduled": issued[0] if issued else "",
                "issued": issued[1] if issued else "",
                "n": len(errors),
                "exceptions": hits,
                "rate": hits / len(errors),
                "mean_pinball": statistics.fmean(loss(error, tau) for error in errors),
            }
        )
    return periods


def primary_comparison(primary_daily):
    primary = []
    if primary_daily:
        blocks = [primary_daily[t] for t in sorted(primary_daily)]
        n = sum(count for _, count in blocks)
        lo, hi = session_bootstrap(blocks)
        primary.append(
            {
                "dataset": "b3_real",
                "period": "full",
                "model_a": "Realized-CAViaR",
                "model_b": "GARCH-t",
                "n": n,
                "sessions": len(blocks),
                "block_sessions": 5,
                "draws": 10000,
                "mean_loss_diff_bp": 1e4 * sum(total for total, _ in blocks) / n,
                "ci95_low_bp": 1e4 * lo,
                "ci95_high_bp": 1e4 * hi,
            }
        )

    return primary


def code_version(output):
    def git(*args):
        return subprocess.run(
            ["git", "-C", ROOT, *args], capture_output=True, text=True, check=False
        ).stdout.strip()

    paths = ["CMakeLists.txt", "engine", "evaluation", "data"]
    if output.resolve().is_relative_to(ROOT):
        paths.append(f":(exclude){output.resolve().relative_to(ROOT).as_posix()}")
    commit = git("rev-parse", "--short", "HEAD")
    dirty = git("status", "--porcelain", "--", *paths)
    return commit + (" with uncommitted changes" if dirty else "")


def significance_counts(per, key):
    a_better = sum(x[key] < 0.05 and x["mean_loss_diff"] < 0 for x in per)
    b_better = sum(x[key] < 0.05 and x["mean_loss_diff"] > 0 for x in per)
    return f"{a_better} / {b_better} / {len(per) - a_better - b_better}"


def report(datasets, confidence, version, losses, summary, dm_rows, periods, primary):
    tau = 1 - confidence
    lines = [
        "Matched comparison: Realized-CAViaR, EWMA-N, EWMA-t and GARCH-t on every stock",
        f"VaR confidence {confidence:g} (expected exception rate {tau:.2%}); daily rolling calibration;",
        "estimation window fixed per dataset: "
        + ", ".join(f"{d} {WINDOW} sessions" for d in datasets)
        + ".",
        f"Code: commit {version}; machine: {platform.processor() or platform.machine()}.",
        "Reference archives use the recorded prices; jump screening is studied in the fault experiment.",
        "Targets: scheduled 15-minute bars from 10:00 to 17:00 with identical observed outcomes for all four models.",
        "",
    ]
    for ds in datasets:
        lines.append(f"{ds}: {sum(1 for t in losses if t[0] == ds)} stocks")
        lines.append(
            f"  {'model':16} {'n':>6} {'exc':>5} {'rate':>7} {'Kupiec rej':>11} {'CC rej':>7} {'pinball (bp)':>13} {'lowest loss':>12} {'ns/update':>10}"
        )
        for s in (x for x in summary if x["dataset"] == ds):
            lines.append(
                f"  {s['model']:16} {s['n']:6d} {s['exceptions']:5d} {s['rate']:7.2%} {s['kupiec_rejections']:5d}/{s['stocks']:<5d}"
                f" {s['cc_rejections']:3d}/{s['stocks']:<3d} {1e4 * s['mean_pinball']:13.4f} {s['lowest_pinball_stocks']:6d}/{s['stocks']:<5d}"
                f" {s['median_latency_ns']:10.1f}"
            )
        lines.append("  Diebold-Mariano on the pinball loss (negative difference = model A better):")
        lines.append(
            f"    {'A vs B':34} {'pooled diff (bp)':>17} {'DM':>7} {'p':>8} {'p Holm':>8}"
            "   per stock, significant at 5% (raw p | Holm p): A better / B better / neither"
        )
        for r in (x for x in dm_rows if x["dataset"] == ds and x["scope"] == "pooled"):
            per = [
                x
                for x in dm_rows
                if x["dataset"] == ds
                and x["scope"] != "pooled"
                and x["model_a"] == r["model_a"]
                and x["model_b"] == r["model_b"]
            ]

            lines.append(
                f"    {r['model_a'] + ' vs ' + r['model_b']:34} {1e4 * r['mean_loss_diff']:17.4f} {r['dm_stat']:7.2f} {r['p_value']:8.4f}"
                f" {r['p_holm']:8.4f}   {significance_counts(per, 'p_value')} | {significance_counts(per, 'p_holm')}"
            )
        lines.append("")
    lines.append("Opening-hour and post-opening matched results (pinball in bp):")
    for r in periods:
        if r["period"] != "full":
            lines.append(
                f"  {r['dataset']:9} {r['period']:22} {r['version']:12} {r['model']:16} "
                f"{r['n']:6} {r['exceptions']:4} {r['rate']:6.2%} {1e4 * r['mean_pinball']:.4f}"
            )
    if primary:
        r = primary[0]
        lines.append(
            f"B3 full-session paired CAViaR minus GARCH-t: {r['mean_loss_diff_bp']:.4f} bp "
            f"(95% interval {r['ci95_low_bp']:.4f} to {r['ci95_high_bp']:.4f} bp; "
            f"{r['sessions']} sessions, five-session blocks)."
        )
    lines += [
        "Notes: the pooled test uses, at each target time, the mean loss difference over the stocks (it accounts",
        "for the stocks moving together). p-values are asymptotic (normal), Newey-West variance with Bartlett weights.",
        "p Holm: Holm-adjusted for multiple comparisons (family-wise 5%); families are, per dataset, the pooled tests of",
        "the six pairs of models, and, per dataset and pair, the tests of the individual stocks.",
        "Latency: median over the stocks of each run's model-stage mean (batches of 1000 updates); machine-dependent.",
    ]
    return "\n".join(lines) + "\n"


def write_table(path, rows):
    # Keep the original precision of strings taken directly from the engine.
    write_csv(
        path, [{k: f"{v:.6g}" if isinstance(v, float) else v for k, v in row.items()} for row in rows]
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--confidence", type=float, default=CONFIDENCE)
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--out", type=Path, default=RESULTS / "comparison")
    ap.add_argument("--datasets", default=",".join(DATASETS))
    args = ap.parse_args()
    tau = 1 - args.confidence
    datasets = args.datasets.split(",")
    if not set(datasets) <= set(DATASETS) or len(set(datasets)) != len(datasets):
        ap.error(f"choose one or both datasets from {DATASETS}, without duplicates")
    version = code_version(args.out)
    runs = run_stocks(datasets, args.confidence, args.jobs)
    stocks, hours, losses, latency, errors, issuance, daily = collect_results(runs, tau)
    summary = summarize(datasets, stocks, latency, tau)
    comparisons = compare_losses(datasets, losses)
    periods = summarize_periods(errors, issuance, tau)
    primary = primary_comparison(daily)

    write_table(args.out / "summary.csv", summary)
    write_table(args.out / "by_stock.csv", stocks)
    write_table(args.out / "by_hour.csv", hours)
    write_table(args.out / "diebold_mariano.csv", comparisons)
    write_table(args.out / "by_period.csv", periods)
    if primary:
        write_table(args.out / "primary_comparison.csv", primary)
    text = report(datasets, args.confidence, version, losses, summary, comparisons, periods, primary)
    (args.out / "report.txt").write_text(text, encoding="utf-8")
    print(text)
    print(f"tables written to {args.out}")


if __name__ == "__main__":
    main()
