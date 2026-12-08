"""Regenerate the thesis figures: uv run --with matplotlib --with scipy python docs/thesis/generate_figures.py."""

import csv
import math
from pathlib import Path
from statistics import median

import matplotlib
import numpy as np
from scipy.stats import norm, t

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyArrowPatch, FancyBboxPatch
from matplotlib.path import Path as PlotPath

HERE = Path(__file__).resolve().parent
RESULTS = HERE.parents[1] / "evaluation" / "comparison"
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


def save(figure, name, *, svg_path=None):
    figure.savefig(HERE / "media" / f"{name}.pdf", bbox_inches="tight",
                   pad_inches=0.08, metadata={"CreationDate": None})
    if svg_path is not None:
        with matplotlib.rc_context({"svg.fonttype": "none", "svg.hashsalt": name}):
            figure.savefig(svg_path, bbox_inches="tight", pad_inches=0.08,
                           metadata={"Date": None})
        svg = svg_path.read_text(encoding="utf-8")
        svg_path.write_text("\n".join(line.rstrip() for line in svg.splitlines()) + "\n",
                            encoding="utf-8")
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
    fig, (rate, loss) = plt.subplots(1, 2, figsize=(6.35, 2.78), layout="constrained")
    data = {(row["dataset"], row["model"]): row for row in rows("summary.csv")}
    for dataset, label, color, offset in (
        ("synthetic", "Simulated", BLUE, -.17), ("b3_real", "B3", RUST, .17),
    ):
        y = np.arange(len(MODELS)) + offset
        for ax, key, scale, fmt in (
            (rate, "rate", 100, "%.2f"), (loss, "mean_pinball", 10000, "%.4f"),
        ):
            values = [scale * float(data[dataset, model][key]) for model in MODELS]
            bars = ax.barh(y, values, height=.29, color=color, label=label)
            ax.bar_label(bars, fmt=fmt, padding=3, fontsize=8.5)
    model_axis(rate)
    model_axis(loss, labels=False)
    rate.axvline(1, ls="--", color=INK, lw=1, zorder=3)
    rate.set(title="Exception rate", xlabel="Exceptions (%)", xlim=(0, 2.65))
    loss.set(title="Mean quantile loss", xlabel="Loss (bp)", xlim=(0, 1.73))
    rate.legend(frameon=False, ncols=2, loc="upper left", bbox_to_anchor=(0, -.24))
    save(fig, "forecast-quality")


def hourly_exception_rates():
    fig, axes = plt.subplots(1, 2, figsize=(6.35, 2.8), sharey=True, layout="constrained")
    data = rows("by_hour.csv")
    styles = ((BLUE, "o"), ("#647a30", "s"), ("#665091", "^"), (RUST, "D"))
    for ax, (dataset, title) in zip(axes, (("b3_real", "B3"), ("synthetic", "Simulated"))):
        ax.set_axisbelow(True)
        ax.grid(axis="y", color=GRID, lw=.65)
        ax.axhline(1, color=INK, ls="--", lw=.9, label="1% target")
        for model, label, (color, marker) in zip(MODELS, DISPLAY, styles):
            hourly = sorted(
                (int(row["hour"]), 100 * int(row["exceptions"]) / int(row["n"]))
                for row in data if row["dataset"] == dataset and row["model"] == model
            )
            hours, rates = zip(*hourly)
            ax.plot(hours, rates, color=color, marker=marker, ms=4, lw=1.4, label=label)
        ax.set(title=title, xticks=range(10, 17), ylim=(0, None))
    axes[0].set_ylabel("Exceptions (%)")
    fig.supxlabel("Target start hour (exchange-local)", fontsize=10)
    handles, labels = axes[0].get_legend_handles_labels()
    fig.legend(handles[1:] + handles[:1], labels[1:] + labels[:1],
               loc="outside upper center", ncols=3, frameon=False, fontsize=9)
    save(fig, "hourly-exception-rates")


def computational_cost():
    fig, (update, fit) = plt.subplots(1, 2, figsize=(6.35, 2.28), layout="constrained")
    data = rows("xpet3_cost.csv")
    maxima = []
    for ax, key, fmt, color in (
        (update, "mean_ns", "%.1f", BLUE), (fit, "median_fit_ms", "%.3f", RUST),
    ):
        values = [median(float(r[key]) for r in data if r["model"] == m) for m in MODELS]
        maxima.append(max(values))
        bars = ax.barh(np.arange(len(MODELS)), values, height=.54, color=color)
        ax.bar_label(bars, fmt=fmt, padding=4)
    model_axis(update)
    model_axis(fit, labels=False)
    fit.spines["left"].set_visible(False)
    update.set(title="Update step", xlabel="Time per update (ns)", xlim=(0, 1.25 * maxima[0]))
    fit.set(title="Daily fit", xlabel="Time per fit (ms)", xlim=(0, 1.25 * maxima[1]))
    save(fig, "computational-cost")


def feed_robustness():
    fig, axes = plt.subplots(1, 3, figsize=(6.35, 2.20), layout="constrained")
    data = {(r["dataset"], r["scenario"], r["model"]): r for r in rows("feed_faults.csv")}
    scenarios = (
        ("synthetic", "faulty_feed", "Faulty simulated", 1),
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
        ax.set(title=title, xlabel="Affected (%)", xlim=(0, 30), xticks=[0, 10, 20, 30])
    save(fig, "feed-robustness")


def diagram(width, height):
    fig = plt.figure(figsize=(width / 72, height / 72))
    ax = fig.add_axes([0, 0, 1, 1], xlim=(0, width), ylim=(height, 0))
    ax.set_axis_off()
    return fig, ax


def diagram_box(ax, x, y, width, height, label, detail=None, fill="#edf4f6"):
    ax.add_patch(FancyBboxPatch(
        (x - width / 2, y - height / 2), width, height,
        boxstyle="round,pad=0,rounding_size=3",
        facecolor=fill, edgecolor="#8b9da7", linewidth=.8, zorder=3,
    ))
    ax.text(x, y - 5 if detail else y, label, ha="center", va="center",
            fontweight="bold" if detail else "normal", zorder=4)
    if detail:
        ax.text(x, y + 8, detail, ha="center", va="center", fontsize=9, zorder=4)


def diagram_arrow(ax, *points, color=BLUE):
    ax.add_patch(FancyArrowPatch(path=PlotPath(points), arrowstyle="-|>",
                                mutation_scale=10, linewidth=1, color=color, zorder=2))


def rolling_calibration():
    fig, ax = diagram(440, 135)
    columns = (99, 158, 217, 276, 335, 394)
    ax.text(6, 15, "Session", fontweight="bold", va="center")
    for x, session in zip(columns, ("1", "2", "…", "40", "41", "42")):
        ax.text(x, 15, session, ha="center", va="center", fontweight="bold")
        ax.plot([x, x], [26, 109], color=GRID, lw=.7)
    for y, first, last, target in ((50, 0, 3, 4), (94, 1, 4, 5)):
        left, right = columns[first] - 23, columns[last] + 23
        diagram_box(ax, (left + right) / 2, y, right - left, 30,
                    "Fit on 40 completed sessions")
        diagram_box(ax, columns[target], y, 60, 30, "Forecast", "at 10:00", fill=PALE)
    ax.text(6, 50, "First fit", va="center", fontweight="bold")
    ax.text(6, 94, "Next fit", va="center", fontweight="bold")
    ax.text(99, 126, "The training window moves forward one trading session.", color=BLUE)
    save(fig, "rolling-calibration")


def time_of_day_adjustment():
    source = HERE / "figure_data" / "petr4-profile-2026-11-19.csv"
    with source.open(newline="", encoding="utf-8") as file:
        factors = [float(row["factor"]) for row in csv.DictReader(file)]
    fig, (ax, example) = plt.subplots(
        2, 1, figsize=(6.1, 2.95), height_ratios=(3.2, 1), layout="constrained",
    )
    slots = np.arange(len(factors))
    ax.plot(slots, factors, marker="o", ms=3.0, color=BLUE, lw=1.4)
    ax.axhline(1, color="#667a85", ls="--", lw=.9)
    ax.scatter([0, 1], factors[:2], color=RUST, s=29, zorder=3)
    ax.set(xlim=(-.75, 27.65), ylim=(.4, 1.88), ylabel="Scale factor",
           xticks=[0, 3, 7, 11, 15, 19, 23, 27],
           xticklabels=["10:15", "11:00", "12:00", "13:00", "14:00", "15:00", "16:00", "17:00"],
           xlabel="15-minute bar closing time (exchange-local)", yticks=[.5, 1, 1.5])
    ax.grid(axis="y", color=GRID, lw=.6)
    example.set_axis_off()
    observed, adjusted_quantile = -1.2, -1.0
    example.text(.02, .77, "Adjust the observed return at 10:15", weight="bold")
    example.text(.02, .25, f"−1.20% ÷ {factors[0]:.2f} ≈ −{abs(observed / factors[0]):.2f}%")
    example.text(.51, .77, "Rescale the quantile for 10:30", weight="bold")
    example.text(.51, .25, f"−1.00% × {factors[1]:.2f} ≈ −{abs(adjusted_quantile * factors[1]):.2f}%")
    save(fig, "time-of-day-adjustment")


def shock_response():
    events = rows("shock_response.csv")
    market = [row for row in events if row["ticker"] == "XPET3"]
    isolated = [row for row in events if row["ticker"] == "XVAR3"]
    caviar = next(row for row in isolated if row["model"] == "Realized-CAViaR")
    volatility = [row for row in isolated if row["model"] != caviar["model"]]
    ratios = [100 * float(row["shock_ratio"]) for row in volatility]
    fig, ax = diagram(444, 156)
    at_shock, at_confirmation = 253, 384
    ax.text(5, 11, "XPET3  ·  Market-wide crash", va="center", fontweight="bold")
    ax.text(194, 11, "XVAR3  ·  Isolated earnings shock", va="center", fontweight="bold")
    market_time = market[0]["shock_time"][11:16]
    shock_time = caviar["shock_time"][11:16]
    confirmation_time = caviar["first_screened"][11:16]
    ax.text(5, 33, market_time, va="center", color=BLUE, fontweight="bold")
    diagram_box(ax, 87, 61, 164, 32, "All four models issue",
                f"{float(market[0]['first_issued_ratio']):.0%} of unscreened VaR")
    ax.plot([181, 181], [7, 137], color=GRID, lw=.9)
    for x, time, stage in ((at_shock, shock_time, "Shock bar closes"),
                           (at_confirmation, confirmation_time, "Next bar closes")):
        ax.text(x, 33, f"{time}  ·  {stage}", va="center", ha="center",
                color=BLUE, fontweight="bold", fontsize=8.5)
    diagram_box(ax, at_shock, 64, 110, 32, "Volatility models",
                f"Issue at {min(ratios):.0f}–{max(ratios):.0f}%")
    diagram_box(ax, at_confirmation, 64, 110, 32, "VaR recovers", "At least 95%")
    diagram_box(ax, at_shock, 110, 110, 32, "Realized-CAViaR", "No forecast", fill=PALE)
    diagram_box(ax, at_confirmation, 110, 110, 32, "First forecast issued",
                f"{float(caviar['first_issued_ratio']):.0%} of unscreened VaR")
    for y in (64, 110):
        diagram_arrow(ax, (at_shock + 55, y), (at_confirmation - 57, y))
    ax.text(5, 148, "Percentages compare screened and unscreened VaR at the same issue time.",
            fontsize=9, color=BLUE, va="center")
    save(fig, "shock-response")


def replay_architecture():
    fig, ax = diagram(442, 278)
    center, width, height = 221, 186, 32
    stages = (
        (19, "Prepare one stock's timeline", "Load matrices and build the session grid"),
        (65, "Fit the models before the open", "Use the previous 40 trading sessions"),
        (111, "Read inputs available at issue time", "Use returns and four-bar features"),
        (157, "Update states and forecast", "Calculate VaR for the next 15 minutes"),
        (203, "Record the forecast step", "Store VaR, issuance status, and outcome"),
        (257, "Write the CSV files", None),
    )
    for y, label, detail in stages:
        diagram_box(ax, center, y, width, height, label, detail)
    for current, following in zip(stages, stages[1:]):
        diagram_arrow(ax, (center, current[0] + height / 2),
                      (center, following[0] - height / 2 - 1))

    left, right = center - width / 2, center + width / 2
    diagram_arrow(ax, (left, 203), (64, 203), (64, 65), (left - 1, 65))
    diagram_arrow(ax, (right, 203), (380, 203), (380, 111), (right + 1, 111))
    for x, y, label in ((64, 134, "Next trading\nsession"),
                        (380, 157, "Next 15-minute\nslot")):
        ax.text(x, y, label, ha="center", va="center", fontsize=9, color=BLUE,
                bbox={"facecolor": "white", "edgecolor": "none", "pad": 3}, zorder=3)
    ax.text(230, 231, "End of archive", ha="left", va="center", fontsize=9, color=BLUE)
    save(fig, "replay-architecture", svg_path=HERE.parent / "architecture" / "replay.svg")


def replay_components():
    """Static view: the parts of the replay, what they depend on, and the two price paths."""
    fig, ax = diagram(452, 326)
    width, height = 130, 30

    def band(top, bottom, label, right=False):
        ax.add_patch(FancyBboxPatch((4, top), 444, bottom - top, boxstyle="round,pad=0,rounding_size=4",
                                    facecolor="#f7f9fa", edgecolor=GRID, linewidth=.8, zorder=0))
        ax.text(442 if right else 10, top + 9, label, ha="right" if right else "left", va="center",
                fontsize=8.5, style="italic", color="#5b6b75")

    def dashed(*points):
        ax.add_patch(FancyArrowPatch(path=PlotPath(points), arrowstyle="-|>", mutation_scale=10,
                                    linewidth=1, linestyle=(0, (4, 3)), color=INK, zorder=2))

    band(56, 218, "C++ replay, one process per stock")
    band(256, 320, "Python scripts", right=True)

    diagram_box(ax, 226, 24, 190, 30, "Price archive", "recorded prices or a faulty copy")
    diagram_box(ax, 226, 82, 150, height, "Loader", "one price matrix per field")
    diagram_box(ax, 80, 134, width, height, "Screening", "holds isolated jumps")
    diagram_box(ax, 226, 134, width, height, "Input preparation", "returns and features")
    diagram_box(ax, 372, 134, width, height, "Daily fit", "coefficients before the open")
    diagram_box(ax, 372, 194, width, height, "Update and VaR", "at each 15-minute slot")
    diagram_box(ax, 226, 194, width, height, "Logging", "forecasts, status, fits")
    diagram_box(ax, 80, 194, width, height, "Observed returns", "from recorded prices", fill=PALE)
    for x, label, detail in ((80, "Accuracy comparison", "runs stocks, scores, tests"),
                             (226, "Fault comparison", "pairs clean and faulty runs"),
                             (372, "Checks and figures", "causality, timing, plots")):
        diagram_box(ax, x, 292, width, height, label, detail)

    # Model path: screened prices feed preparation, fitting and updates.
    diagram_arrow(ax, (226, 39), (226, 66))
    diagram_arrow(ax, (151, 78), (80, 78), (80, 118))
    diagram_arrow(ax, (145, 134), (160, 134))
    diagram_arrow(ax, (291, 134), (306, 134))
    diagram_arrow(ax, (372, 149), (372, 178))
    diagram_arrow(ax, (282, 149), (316, 178))
    diagram_arrow(ax, (307, 194), (292, 194))
    # Scoring path: recorded prices, never screened, give the outcome each forecast is scored on.
    diagram_arrow(ax, (151, 88), (10, 88), (10, 194), (14, 194), color=RUST)
    diagram_arrow(ax, (145, 194), (160, 194), color=RUST)
    ax.text(80, 164, "scoring path: not screened", ha="center", va="center", fontsize=8.5, color=RUST)
    # Python reads the output files written by the replay.
    dashed((226, 209), (226, 276))
    dashed((226, 236), (80, 236), (80, 276))
    dashed((226, 236), (372, 236), (372, 276))
    ax.text(232, 228, "CSV output files", ha="left", va="center", fontsize=8.5, color=INK)
    dashed((32, 277), (32, 219))
    ax.text(37, 248, "launches\nthe replays", ha="left", va="center", fontsize=8, color=INK)
    save(fig, "replay-components")


def price_matrix_grid():
    width, height = 444, 142
    fig, ax = diagram(width, height)
    for x, label in ((6, "Recorded CSV rows"), (167, "Recorded close matrix"),
                     (327, "AAA3 replay grid")):
        ax.text(x, 12, label, va="center", fontweight="bold")

    csv_lines = (
        "time,ticker,close",
        "10:45,BBB3,26.10",
        "11:00,AAA3,51.30",
        "10:15,BBB3,26.00",
        "10:45,AAA3,51.20",
        "11:00,BBB3,26.20",
    )
    ax.text(6, 32, "\n".join(csv_lines), fontfamily="monospace",
            fontsize=9, linespacing=1.45, va="top")

    def price_table(x, table_width, headings, rows):
        row_height = 18
        table_height = row_height * (len(rows) + 1)
        table = ax.table(cellText=rows, colLabels=headings, cellLoc="center",
                         bbox=(x / width, 1 - (26 + table_height) / height,
                               table_width / width, table_height / height))
        table.auto_set_font_size(False)
        table.set_fontsize(9)
        for (row, col), cell in table.get_celld().items():
            cell.set_edgecolor(GRID)
            cell.set_linewidth(.6)
            if row == 0:
                cell.set_facecolor("#edf4f6")
                cell.get_text().set_fontweight("bold")
            elif rows[row - 1][col] == "Missing":
                cell.set_facecolor(PALE)
                cell.get_text().set_color(RUST)
            elif headings[col] == "AAA3":
                cell.set_facecolor("#edf4f6")

    price_table(167, 129, ("Time", "AAA3", "BBB3"), (
        ("10:15", "Missing", "26.00"),
        ("10:45", "51.20", "26.10"),
        ("11:00", "51.30", "26.20"),
    ))
    price_table(327, 112, ("Time", "AAA3 close"), (
        ("10:15", "Missing"),
        ("10:30", "Missing"),
        ("10:45", "51.20"),
        ("11:00", "51.30"),
    ))
    diagram_arrow(ax, (138, 58), (158, 58))
    diagram_arrow(ax, (301, 58), (321, 58))
    for x, time, note in ((6, "10:15", "Only BBB3 has a close."),
                          (225, "10:30", "No CSV row. The grid adds the slot.")):
        ax.text(x, 131, time, va="center", fontweight="bold", color=RUST, fontsize=9)
        ax.text(x + 31, 131, note, va="center", fontsize=9)
    save(fig, "price-matrix-grid")


def session_boundary():
    fig, ax = diagram(450, 301)
    prices, replay, scoring = 98, 239, 389
    ax.axhspan(118, 208, color="#f2f6f7", zorder=0)
    for x, label in ((prices, "Market data"),
                     (replay, "Forecast replay"), (scoring, "Outcome scoring")):
        ax.plot([x, x], [27, 296], color="#8b9da7", linewidth=.85, zorder=1)
        diagram_box(ax, x, 15, 106, 24, label)

    def message(start, end, y, label, color=BLUE):
        diagram_arrow(ax, (start, y), (end - 1, y), color=color)
        ax.text(start + 6, y - 4, label, ha="left", va="bottom",
                fontsize=9, color=color, zorder=4)

    def time_mark(y, label):
        ax.text(3, y, label, ha="left", va="center", fontsize=9,
                fontweight="bold", zorder=4)

    time_mark(49, "Before open")
    message(prices, replay, 49, "Previous 40 sessions")
    diagram_box(ax, replay, 67, 94, 19, "Fit models")
    time_mark(101, "10:00")
    message(replay, scoring, 101, "VaR for 10:00–10:15")

    for top, close, interval_start, next_close in (
        (137, "10:15", "10:00", "10:30"),
        (222, "10:30", "10:15", "10:45"),
    ):
        time_mark(top, close)
        message(prices, scoring, top, f"Recorded return for {interval_start}–{close}", RUST)
        diagram_box(ax, scoring, top + 14, 102, 17, f"Score {interval_start} VaR", fill=PALE)
        message(prices, replay, top + 26, f"Model input at {close}")
        diagram_box(ax, replay, top + 40, 91, 17, "Update states")
        message(replay, scoring, top + 67, f"VaR for {close}–{next_close}")
    save(fig, "session-boundary")


if __name__ == "__main__":
    position_threshold()
    lower_tail()
    distribution_tails()
    realized_features()
    quantile_loss()
    forecast_quality()
    hourly_exception_rates()
    computational_cost()
    feed_robustness()
    rolling_calibration()
    time_of_day_adjustment()
    shock_response()
    replay_architecture()
    replay_components()
    price_matrix_grid()
    session_boundary()
