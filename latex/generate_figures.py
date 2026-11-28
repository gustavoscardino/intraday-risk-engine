"""Regenerate the thesis figures: uv run --with matplotlib --with scipy python latex/generate_figures.py."""

import csv
import math
from pathlib import Path
from statistics import median

import matplotlib
import numpy as np
from scipy.stats import norm, t

matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
RESULTS = HERE.parent / "realized_caviar" / "comparison"
INK = "#172c39"
BLUE = "#18647e"
RUST = "#a53b24"
PALE = "#f6e5df"
GRID = "#d8dee2"
MODELS = ("EWMA-N", "EWMA-t", "GARCH-t", "Realized-CAViaR")
DISPLAY = ("EWMA-Normal", "EWMA-t", "GARCH-t", "Realized-CAViaR")

plt.rcParams.update({
    "font.family": ["Arial", "DejaVu Sans"],
    "font.size": 10,
    "text.color": INK,
    "axes.labelcolor": INK,
    "axes.edgecolor": INK,
    "xtick.color": INK,
    "ytick.color": INK,
    "axes.spines.top": False,
    "axes.spines.right": False,
    "axes.titleweight": "bold",
    "axes.titlesize": 11,
    "pdf.fonttype": 42,
    "mathtext.fontset": "dejavusans",
})


def save(figure, name):
    figure.savefig(HERE / "media" / f"{name}.pdf", bbox_inches="tight",
                   pad_inches=0.08, metadata={"CreationDate": None})
    plt.close(figure)


def rows(name):
    with (RESULTS / name).open(newline="", encoding="utf-8") as source:
        return list(csv.DictReader(source))


def position_threshold():
    fig, ax = plt.subplots(figsize=(6.25, 2.25), layout="constrained")
    current, var = 4950, 49.50
    cutoff = current - var
    ax.axhspan(4877, cutoff, color=PALE)
    ax.axhline(cutoff, ls="--", lw=1.25, color=RUST)
    ax.text(0.035, cutoff + 3, "Threshold value: BRL 4,900.50", color=RUST, va="bottom")
    for stop in (4970, 4920, 4890):
        color = RUST if stop < cutoff else BLUE
        ax.plot([0, 1], [current, stop], marker="o", ms=4, color=color, lw=1.65)
    ax.text(1.055, 4970, "Gain of BRL 20", va="center")
    ax.text(1.055, 4920, "Loss of BRL 30", va="center")
    ax.text(1.055, 4890, "Loss of BRL 60\nVaR exception", va="center", color=RUST)
    ax.set(xlim=(-0.025, 1.68), ylim=(4877, 4983), ylabel="Position value (BRL)",
           xticks=[0, 1], xticklabels=["11:00  ·  Forecast issued", "11:15  ·  Outcome observed"],
           yticks=[4900, 4950, 4975], yticklabels=["4,900", "4,950", "4,975"])
    save(fig, "var-threshold")


def lower_tail():
    fig, ax = plt.subplots(figsize=(6.25, 2.25), layout="constrained")
    scale = 0.4
    cutoff = norm.ppf(0.01, scale=scale)
    x = np.linspace(-1.65, 1.50, 501)
    tail = x[x <= cutoff]
    ax.plot(x, norm.pdf(x, scale=scale), color=BLUE, lw=2)
    ax.fill_between(tail, norm.pdf(tail, scale=scale), color=RUST, alpha=.65)
    ax.axvline(cutoff, color=RUST, ls="--", lw=1.25)
    ax.annotate("1% probability\nin the shaded tail", xy=(-1.10, .025),
                xytext=(-1.56, .56), ha="left", color=RUST,
                arrowprops={"arrowstyle": "->", "color": RUST})
    ax.text(cutoff + .05, .79, "1% quantile\n−0.93%", color=RUST)
    ax.set(xlim=(-1.65, 1.51), ylim=(0, 1.07), xlabel="Next-bar log return (%)",
           ylabel="Probability density", yticks=[0, .5, 1])
    save(fig, "return-lower-tail")


def distribution_tails():
    fig, ax = plt.subplots(figsize=(6.25, 2.48), layout="constrained")
    nu = 5
    scale = math.sqrt((nu - 2) / nu)
    x = np.linspace(-5.0, -1.25, 501)
    normal_cutoff = norm.ppf(.01)
    student_cutoff = t.ppf(.01, nu) * scale
    ax.plot(x, norm.pdf(x), label="Normal", color=BLUE, lw=2)
    ax.plot(x, t.pdf(x / scale, nu) / scale, label="Student-t (5 degrees of freedom)",
            color=RUST, lw=2, ls="--")
    for cutoff, color, density, anchor, align in (
        (student_cutoff, RUST, t.pdf(student_cutoff / scale, nu) / scale, (-4.60, .073), "left"),
        (normal_cutoff, BLUE, norm.pdf(normal_cutoff), (-1.42, .165), "right"),
    ):
        ax.vlines(cutoff, 0, density, color=color, ls=":", lw=1.5)
        ax.scatter(cutoff, density, color=color, s=25, zorder=3)
        ax.annotate(f"1% quantile: −{abs(cutoff):.3f}",
                    xy=(cutoff, density), xytext=anchor, ha=align, color=color,
                    arrowprops={"arrowstyle": "->", "color": color})
    ax.legend(frameon=False, loc="upper left")
    ax.set(xlim=(-5, -1.22), ylim=(0, .22), xlabel="Standardized return (standard deviations)",
           ylabel="Probability density")
    save(fig, "normal-student-tails")


def realized_features():
    fig, (signed, squared) = plt.subplots(1, 2, figsize=(6.25, 2.4), layout="constrained")
    returns = np.array([.5, -.5, .5, -1.])
    bar = np.arange(1, 5)
    colors = [BLUE if value >= 0 else RUST for value in returns]
    signed.bar(bar, returns, width=.61, color=colors)
    squared.bar(bar, returns ** 2, width=.61, color=colors)
    for ax in (signed, squared):
        ax.axhline(0, color=INK, lw=.8)
        ax.set(xlabel="15-minute bar in preceding hour", xticks=bar, xlim=(.45, 4.55))
        ax.set_axisbelow(True)
        ax.grid(axis="y", color=GRID, lw=.6)
    signed.set(title="Signed returns sum to −0.50%", ylabel="Log return (%)", ylim=(-1.13, .75))
    squared.set(title="Squared returns sum to 1.75", ylabel="Squared return (%²)", ylim=(0, 1.15))
    save(fig, "realized-features")


def quantile_loss():
    fig, ax = plt.subplots(figsize=(6.25, 2.24), layout="constrained")
    x = np.linspace(-1.25, 1.25, 101)
    loss = 100 * np.maximum(.01 * x, -.99 * x)
    ax.plot(x[x <= 0], loss[x <= 0], color=RUST, lw=2)
    ax.plot(x[x >= 0], loss[x >= 0], color=BLUE, lw=2)
    ax.axvline(0, color=INK, lw=.8, ls=":")
    ax.scatter([-1, 1], [99, 1], c=[RUST, BLUE], s=25, zorder=3)
    ax.annotate("Breach of 1 point\n99 bp penalty", xy=(-1, 99), xytext=(-.78, 101),
                color=RUST, arrowprops={"arrowstyle": "->", "color": RUST})
    ax.annotate("Return 1 point above threshold\n1 bp penalty", xy=(1, 1),
                xytext=(.11, 53), color=BLUE,
                arrowprops={"arrowstyle": "->", "color": BLUE})
    ax.set(xlim=(-1.25, 1.29), ylim=(-4, 132), ylabel="Quantile loss (bp)",
           xlabel="Observed return minus forecast threshold (percentage points)",
           xticks=[-1, -.5, 0, .5, 1], yticks=[0, 25, 50, 75, 100, 125])
    save(fig, "quantile-loss")


def model_axis(ax, labels=True):
    ax.set_yticks(range(len(MODELS)), DISPLAY if labels else [""] * len(MODELS))
    ax.set_ylim(len(MODELS) - .48, -.52)
    ax.tick_params(axis="y", length=0)
    ax.set_axisbelow(True)
    ax.grid(axis="x", color=GRID, lw=.65)


def forecast_quality():
    fig, (rate, loss) = plt.subplots(1, 2, figsize=(6.35, 2.46), layout="constrained")
    data = {(row["dataset"], row["model"]): row for row in rows("summary.csv")}
    for dataset, label, symbol, color, offset in (
        ("synthetic", "Simulated", "o", BLUE, -.15), ("b3_real", "B3", "^", RUST, .15),
    ):
        y = np.arange(len(MODELS)) + offset
        rate.scatter([100 * float(data[dataset, m]["rate"]) for m in MODELS], y,
                     color=color, marker=symbol, s=32, label=label, zorder=3)
        loss.scatter([10000 * float(data[dataset, m]["mean_pinball"]) for m in MODELS],
                     y, color=color, marker=symbol, s=32, zorder=3)
    model_axis(rate)
    model_axis(loss, labels=False)
    rate.axvline(1, ls="--", color=INK, lw=1)
    rate.set(title="Exception rate", xlabel="Exceptions (%)", xlim=(.86, 2.22))
    loss.set(title="Mean quantile loss", xlabel="Loss (bp)", xlim=(1.10, 1.26))
    rate.legend(frameon=False, ncols=2, loc="upper left", bbox_to_anchor=(0, -.28))
    save(fig, "forecast-quality")


def computational_cost():
    fig, (update, fit) = plt.subplots(1, 2, figsize=(6.35, 2.28), layout="constrained")
    data = rows("xpet3_cost.csv")
    for ax, key, fmt, color in (
        (update, "mean_ns", ".1f", BLUE), (fit, "median_fit_ms", ".3f", RUST),
    ):
        values = [median(float(r[key]) for r in data if r["model"] == m) for m in MODELS]
        for i, value in enumerate(values):
            ax.scatter(value, i, color=color, s=35, zorder=3)
            ax.annotate(format(value, fmt), (value, i), xytext=(5, 0),
                        textcoords="offset points", va="center", color=INK)
    model_axis(update)
    model_axis(fit, labels=False)
    update.set(title="Model stage", xlabel="Time per forecast (ns)", xlim=(0, 24))
    fit.set(title="Daily calibration", xlabel="Time per fit (ms, log scale)", xlim=(.045, 115))
    fit.set_xscale("log")
    fit.set_xticks([.1, 1, 10, 100], ["0.1", "1", "10", "100"])
    save(fig, "computational-cost")


def feed_robustness():
    fig, axes = plt.subplots(1, 3, figsize=(6.35, 2.20), layout="constrained")
    data = {(r["dataset"], r["scenario"], r["model"]): r for r in rows("feed_faults.csv")}
    scenarios = (
        ("synthetic", "faulty_feed", "Faulty synthetic", 1),
        ("synthetic", "combined", "Combined / simulated", 10),
        ("b3_real", "combined", "Combined / B3", 10),
    )
    for idx, (ax, (dataset, scenario, title, tolerance)) in enumerate(zip(axes, scenarios)):
        for y, model in enumerate(MODELS):
            row = data[dataset, scenario, model]
            unmatched = int(row["clean_only"]) + int(row["faulty_only"]) if scenario == "faulty_feed" else 0
            affected = (int(row["shifted"]) + unmatched) / (int(row["comparable"]) + unmatched)
            ax.barh(y, 100 * affected, height=.5, color=BLUE)
        model_axis(ax, labels=idx == 0)
        ax.axvline(tolerance, color=RUST, ls="--", lw=1.35)
        ax.set(title=title, xlabel="Affected (%)", xlim=(0, 25), xticks=[0, 10, 20])
    save(fig, "feed-robustness")


if __name__ == "__main__":
    position_threshold()
    lower_tail()
    distribution_tails()
    realized_features()
    quantile_loss()
    forecast_quality()
    computational_cost()
    feed_robustness()
