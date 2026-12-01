"""Matched comparison over every stock of the shared datasets, with Diebold-Mariano tests.

Runs `realized_caviar` once per stock of data/synthetic and data/b3_real (Realized-CAViaR, EWMA-N,
GARCH-t and EWMA-t on the same targets), with a FIXED estimation window passed explicitly (the
default would depend on the length of the file), and consolidates:

  summary.csv          per dataset and model: exceptions pooled over the stocks, Kupiec / CC
                       rejections, mean pinball loss, stocks where the model has the lowest loss,
                       model-stage latency and state size
  by_stock.csv         the backtest of every stock and model
  by_hour.csv          exceptions per hour of the target start, pooled over the stocks
  by_period.csv        full session, opening hour and matched post-opening results
  primary_comparison.csv  session-block interval for the primary paired B3 comparison
  diebold_mariano.csv  every pair of models: per stock and pooled, the mean pinball-loss
                       difference, the DM statistic (Newey-West variance), its p-value and the
                       Holm-adjusted p-value (multiple comparisons)
  report.txt           the same as readable tables, with the configuration of the run

Raw runs go to evaluation/results/comparison/ (not versioned); the consolidated tables to
evaluation/comparison/ (versioned). Standard library only.

    python evaluation/tools/compare_all.py [--confidence .99] [--jobs 4]
"""
import argparse
import concurrent.futures
import csv
import itertools
import math
import os
import platform
import random
import statistics
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
EVALUATION = HERE.parent
REPO = EVALUATION.parent
WINDOWS = {"synthetic": 40, "b3_real": 40}  # sessions: the same window in every engine (synthetic has 150, b3_real 87)
ORDER = ["Realized-CAViaR", "EWMA-N", "EWMA-t", "GARCH-t"]


def find_exe():
    build = REPO / "build" / "replay"
    for rel in ("realized_caviar.exe", "Release/realized_caviar.exe", "realized_caviar"):
        p = build / rel
        if p.exists():
            return p
    sys.exit("realized_caviar is not built: run replay/build.bat (Windows) or replay/build.sh first")


def read(path):
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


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
    for row in read(path / "forecasts.csv"):
        if row["evaluated"] == "1":
            errors[row["model"]][int(row["target_time"])] = float(row["target_return"]) - float(row["quantile"])
    return errors


def loss(error, tau):
    return error * (tau - (error < 0))


def session_bootstrap(blocks, draws=10000, width=5):
    """Circular moving-block bootstrap of session totals. Stocks and bars stay together."""
    rng = random.Random(2026)
    n = len(blocks)
    sims = []
    for _ in range(draws):
        indices = []
        while len(indices) < n:
            start = rng.randrange(n)
            indices.extend((start + j) % n for j in range(min(width, n-len(indices))))
        sims.append(sum(blocks[i][0] for i in indices) / sum(blocks[i][1] for i in indices))
    sims.sort()
    return sims[int(draws*.025)], sims[int(draws*.975)]


def run_stock(exe, dataset, ticker, confidence, raw_root):
    out = raw_root / dataset / ticker
    cmd = [str(exe), "--data", str(REPO / "data" / dataset), "--ticker", ticker,
           "--window-days", str(WINDOWS[dataset]), "--confidence", str(confidence), "--no-jump-filter", "--out", str(out)]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(f"{dataset} {ticker}: {proc.stderr.strip()}")
    legacy = out.with_name(ticker + "-session-only")
    proc = subprocess.run(cmd[:-1] + [str(legacy), "--session-only"], capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(f"{dataset} {ticker} session-only: {proc.stderr.strip()}")
    return dataset, ticker, out, legacy


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--confidence", type=float, default=0.99)
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--out", type=Path, default=EVALUATION / "comparison")
    ap.add_argument("--datasets", default="synthetic,b3_real")
    args = ap.parse_args()
    tau = 1 - args.confidence
    exe = find_exe()
    raw_root = EVALUATION / "results" / "comparison"
    datasets = [d for d in args.datasets.split(",") if d]
    # code version, read before anything is written (the output folder itself is not code)
    commit = subprocess.run(["git", "-C", str(REPO), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "-C", str(REPO), "status", "--porcelain", "--", "CMakeLists.txt", "replay", "common", "evaluation",
                            f":(exclude){args.out.resolve().relative_to(REPO).as_posix()}" if args.out.resolve().is_relative_to(REPO) else "."],
                           capture_output=True, text=True).stdout.strip()

    jobs = [(ds, row["ticker"]) for ds in datasets for row in read(REPO / "data" / ds / "assets.csv")]
    print(f"{len(jobs)} runs ({', '.join(f'{d}: window {WINDOWS[d]} sessions' for d in datasets)}), {args.jobs} at a time")
    runs = []
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for ds, ticker, out, legacy in pool.map(lambda j: run_stock(exe, j[0], j[1], args.confidence, raw_root), jobs):
            runs.append((ds, ticker, out, legacy))
            print(f"  {ds:9} {ticker}")

    by_stock, by_hour, losses, latency = [], defaultdict(lambda: [0, 0]), {}, defaultdict(list)
    period_errors = defaultdict(list)
    period_issuance = defaultdict(lambda: [0, 0])
    primary_daily = defaultdict(lambda: [0, 0])
    for ds, ticker, out, legacy in runs:
        for r in read(out / "backtest_summary.csv"):
            by_stock.append({"dataset": ds, "ticker": ticker, **r})
        for r in read(out / "backtest_by_hour.csv"):
            acc = by_hour[(ds, r["model"], int(r["hour"]))]
            acc[0] += int(r["n"]); acc[1] += int(r["exceptions"])
        for r in read(out / "benchmark.csv"):
            latency[(ds, r["model"])].append((float(r["mean_ns"]), int(r["state_bytes"])))
        current, reference = forecast_errors(out), forecast_errors(legacy)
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
                reference[m][t] for t in selections["post_opening_matched"])
        for row in read(out / "availability.csv"):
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
        for r in read(out / "backtest_summary.csv"):  # sanity: same loss as the engine reports
            s = series[r["model"]]
            assert math.isclose(sum(s.values()) / len(s), float(r["mean_pinball"]), rel_tol=1e-9), (ds, ticker, r["model"])

    models = [m for m in ORDER if any(r["model"] == m for r in by_stock)]
    models += sorted({r["model"] for r in by_stock} - set(models))

    # ---- summary per dataset and model
    summary = []
    for ds in datasets:
        rows = [r for r in by_stock if r["dataset"] == ds]
        best = defaultdict(int)
        for ticker in {r["ticker"] for r in rows}:
            stock = [r for r in rows if r["ticker"] == ticker]
            best[min(stock, key=lambda r: float(r["mean_pinball"]))["model"]] += 1
        for m in models:
            mr = [r for r in rows if r["model"] == m]
            n = sum(int(r["n"]) for r in mr); exc = sum(int(r["exceptions"]) for r in mr)
            lat = sorted(x[0] for x in latency[(ds, m)])
            summary.append({
                "dataset": ds, "model": m, "stocks": len(mr), "n": n, "exceptions": exc,
                "rate": exc / n, "expected_rate": tau,
                "kupiec_rejections": sum(float(r["kupiec_p"]) < 0.05 for r in mr),
                "cc_rejections": sum(float(r["conditional_coverage_p"]) < 0.05 for r in mr),
                "mean_pinball": sum(float(r["mean_pinball"]) for r in mr) / len(mr),
                "lowest_pinball_stocks": best[m],
                "median_latency_ns": lat[len(lat) // 2],
                "state_bytes": latency[(ds, m)][0][1],
            })

    # ---- Diebold-Mariano on the pinball loss: per stock and pooled (cross-sectional mean)
    dm_rows = []
    for ds in datasets:
        tickers = sorted(t for d, t in losses if d == ds)
        for a, b in itertools.combinations(models, 2):
            pooled = defaultdict(list)
            for t in tickers:
                la, lb = losses[(ds, t)][a], losses[(ds, t)][b]
                times = sorted(set(la) & set(lb))
                d = [la[x] - lb[x] for x in times]
                for x in times:
                    pooled[x].append(la[x] - lb[x])
                n, mean, stat, p = diebold_mariano(d)
                dm_rows.append({"dataset": ds, "scope": t, "model_a": a, "model_b": b, "n": n,
                                "mean_loss_diff": mean, "dm_stat": stat, "p_value": p})
            d = [sum(v) / len(v) for _, v in sorted(pooled.items())]
            n, mean, stat, p = diebold_mariano(d)
            dm_rows.append({"dataset": ds, "scope": "pooled", "model_a": a, "model_b": b, "n": n,
                            "mean_loss_diff": mean, "dm_stat": stat, "p_value": p})

    # ---- Holm correction for multiple comparisons. Families: per dataset, the pooled tests of
    # every pair of models; per dataset and pair, the tests of every stock.
    families = defaultdict(list)
    for r in dm_rows:
        key = (r["dataset"], "pooled") if r["scope"] == "pooled" else (r["dataset"], r["model_a"], r["model_b"])
        families[key].append(r)
    for rows in families.values():
        for r, p in zip(rows, holm([r["p_value"] for r in rows])):
            r["p_holm"] = p

    periods = []
    for (ds, period, version, model), errors in period_errors.items():
        if not errors:
            continue
        issued = period_issuance.get((ds, period, model)) if version == "full_session" else None
        hits = sum(error < 0 for error in errors)
        periods.append({"dataset": ds, "period": period, "version": version, "model": model,
                        "scheduled": issued[0] if issued else "", "issued": issued[1] if issued else "",
                        "n": len(errors), "exceptions": hits, "rate": hits / len(errors),
                        "mean_pinball": statistics.fmean(loss(error, tau) for error in errors)})
    primary = []
    if primary_daily:
        blocks = [primary_daily[t] for t in sorted(primary_daily)]
        n = sum(count for _, count in blocks)
        lo, hi = session_bootstrap(blocks)
        primary.append(dict(dataset="b3_real", period="full", model_a="Realized-CAViaR", model_b="GARCH-t",
                            n=n, sessions=len(blocks), block_sessions=5, draws=10000,
                            mean_loss_diff_bp=1e4*sum(total for total, _ in blocks)/n,
                            ci95_low_bp=1e4*lo, ci95_high_bp=1e4*hi))

    # ---- outputs
    args.out.mkdir(parents=True, exist_ok=True)

    def write(name, rows, fields):
        with open(args.out / name, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=fields, extrasaction="ignore", lineterminator="\n")
            w.writeheader()
            for r in rows:
                w.writerow({k: (f"{v:.6g}" if isinstance(v, float) else v) for k, v in r.items()})

    write("summary.csv", summary, list(summary[0]))
    write("by_stock.csv", by_stock, ["dataset", "ticker"] + [k for k in by_stock[0] if k not in ("dataset", "ticker")])
    write("by_hour.csv", [{"dataset": ds, "model": m, "hour": h, "n": v[0], "exceptions": v[1], "rate": v[1] / v[0]}
                          for (ds, m, h), v in sorted(by_hour.items())], ["dataset", "model", "hour", "n", "exceptions", "rate"])
    write("diebold_mariano.csv", dm_rows, list(dm_rows[0]))
    write("by_period.csv", periods, list(periods[0]))
    if primary:
        write("primary_comparison.csv", primary, list(primary[0]))

    lines = [
        "Matched comparison: Realized-CAViaR, EWMA-N, EWMA-t and GARCH-t on every stock",
        f"VaR confidence {args.confidence:g} (expected exception rate {tau:.2%}); daily rolling calibration;",
        "estimation window fixed per dataset: " + ", ".join(f"{d} {WINDOWS[d]} sessions" for d in datasets) + ".",
        f"Code: commit {commit}{' with uncommitted changes' if dirty else ''}; machine: {platform.processor() or platform.machine()}.",
        "Reference archives use the recorded prices; jump screening is studied in the fault experiment.",
        "Targets: scheduled 15-minute bars from 10:00 to 17:00 with identical observed outcomes for all four models.",
        "",
    ]
    for ds in datasets:
        lines.append(f"{ds}: {sum(1 for t in losses if t[0] == ds)} stocks")
        lines.append(f"  {'model':16} {'n':>6} {'exc':>5} {'rate':>7} {'Kupiec rej':>11} {'CC rej':>7} {'pinball (bp)':>13} {'lowest loss':>12} {'ns/update':>10}")
        for s in (x for x in summary if x["dataset"] == ds):
            lines.append(f"  {s['model']:16} {s['n']:6d} {s['exceptions']:5d} {s['rate']:7.2%} {s['kupiec_rejections']:5d}/{s['stocks']:<5d}"
                         f" {s['cc_rejections']:3d}/{s['stocks']:<3d} {1e4 * s['mean_pinball']:13.4f} {s['lowest_pinball_stocks']:6d}/{s['stocks']:<5d}"
                         f" {s['median_latency_ns']:10.1f}")
        lines.append("  Diebold-Mariano on the pinball loss (negative difference = model A better):")
        lines.append(f"    {'A vs B':34} {'pooled diff (bp)':>17} {'DM':>7} {'p':>8} {'p Holm':>8}"
                     "   per stock, significant at 5% (raw p | Holm p): A better / B better / neither")
        for r in (x for x in dm_rows if x["dataset"] == ds and x["scope"] == "pooled"):
            per = [x for x in dm_rows if x["dataset"] == ds and x["scope"] != "pooled" and x["model_a"] == r["model_a"] and x["model_b"] == r["model_b"]]

            def counts(key):
                a_better = sum(x[key] < 0.05 and x["mean_loss_diff"] < 0 for x in per)
                b_better = sum(x[key] < 0.05 and x["mean_loss_diff"] > 0 for x in per)
                return f"{a_better} / {b_better} / {len(per) - a_better - b_better}"
            lines.append(f"    {r['model_a'] + ' vs ' + r['model_b']:34} {1e4 * r['mean_loss_diff']:17.4f} {r['dm_stat']:7.2f} {r['p_value']:8.4f}"
                         f" {r['p_holm']:8.4f}   {counts('p_value')} | {counts('p_holm')}")
        lines.append("")
    lines.append("Opening-hour and post-opening matched results (pinball in bp):")
    for r in periods:
        if r["period"] != "full":
            lines.append(f"  {r['dataset']:9} {r['period']:22} {r['version']:12} {r['model']:16} "
                         f"{r['n']:6} {r['exceptions']:4} {r['rate']:6.2%} {1e4*r['mean_pinball']:.4f}")
    if primary:
        r = primary[0]
        lines.append(f"B3 full-session paired CAViaR minus GARCH-t: {r['mean_loss_diff_bp']:.4f} bp "
                     f"(95% interval {r['ci95_low_bp']:.4f} to {r['ci95_high_bp']:.4f} bp; "
                     f"{r['sessions']} sessions, five-session blocks).")
    lines += [
        "Notes: the pooled test uses, at each target time, the mean loss difference over the stocks (it accounts",
        "for the stocks moving together). p-values are asymptotic (normal), Newey-West variance with Bartlett weights.",
        "p Holm: Holm-adjusted for multiple comparisons (family-wise 5%); families are, per dataset, the pooled tests of",
        "the six pairs of models, and, per dataset and pair, the tests of the individual stocks.",
        "Latency: median over the stocks of each run's model-stage mean (batches of 1000 updates); machine-dependent.",
    ]
    (args.out / "report.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    print(f"tables written to {args.out}")


if __name__ == "__main__":
    main()
