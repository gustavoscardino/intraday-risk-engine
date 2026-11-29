"""Draws the press-release diagram of the replay engine (PNG, 300 dpi).

    python press_release/tools/build_press_figure.py

Writes press_release/build/press_engine_diagram.png. Same palette as the banner and the thesis
figures. Pillow only (no matplotlib needed).
"""
import os
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "press_release" / "build" / "press_engine_diagram.png"
FONTS = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts"

DPI = 300
PX = DPI / 2.54                       # pixels per cm
W, H = int(19.0 * PX), int(7.0 * PX)

INK, BLUE, RUST = "#172C39", "#18647E", "#A53B24"
BLUE_TINT, RUST_TINT, WHITE = "#E8F0F3", "#F6E5DF", "#FFFFFF"


def font(bold, pt):
    return ImageFont.truetype(str(FONTS / ("arialbd.ttf" if bold else "arial.ttf")), int(pt * DPI / 72))


def centered(d, box, lines):
    """lines: [(text, font, color)], drawn centred in box (x0, y0, x1, y1)."""
    x0, y0, x1, y1 = box
    heights = [f.getbbox("Hg")[3] for _, f, _ in lines]
    gap = int(0.08 * PX)
    total = sum(heights) + gap * (len(lines) - 1)
    y = (y0 + y1 - total) / 2
    for (text, f, color), h in zip(lines, heights):
        d.text(((x0 + x1) / 2, y), text, font=f, fill=color, anchor="ma")
        y += h + gap


def box(d, rect, fill, outline, lines, radius=0.25):
    d.rounded_rectangle(rect, radius=int(radius * PX), fill=fill, outline=outline, width=int(0.05 * PX))
    centered(d, rect, lines)


def arrow(d, start, end, color=INK):
    (x0, y0), (x1, y1) = start, end
    width, head = int(0.06 * PX), int(0.22 * PX)
    if y0 == y1:                      # horizontal, pointing right
        d.line([(x0, y0), (x1 - head, y1)], fill=color, width=width)
        d.polygon([(x1, y1), (x1 - head, y1 - head * 0.6), (x1 - head, y1 + head * 0.6)], fill=color)
    else:                             # vertical, pointing down
        d.line([(x0, y0), (x1, y1 - head)], fill=color, width=width)
        d.polygon([(x1, y1), (x1 - head * 0.6, y1 - head), (x1 + head * 0.6, y1 - head)], fill=color)


def panel(d, rect, title, color, tint):
    x0, y0, x1, y1 = rect
    d.rounded_rectangle(rect, radius=int(0.3 * PX), fill=tint, outline=color, width=int(0.06 * PX))
    bar = (x0, y0, x1, y0 + int(0.75 * PX))
    d.rounded_rectangle(bar, radius=int(0.3 * PX), fill=color)
    d.rectangle((x0, bar[3] - int(0.3 * PX), x1, bar[3]), fill=color)
    centered(d, bar, [(title, font(True, 11.5), WHITE)])
    return bar[3]


def main():
    img = Image.new("RGB", (W, H), WHITE)
    d = ImageDraw.Draw(img)
    c = lambda v: int(v * PX)          # cm -> px
    lab, small, bold_small = font(True, 11), font(False, 9.5), font(True, 9.5)

    # Replay engine: prices -> checks -> four models -> VaR
    top = (c(0.1), c(0.1), W - c(0.1), c(3.55))
    y_in = panel(d, top, "Replay engine (C++): every model forecasts the same 15-minute targets", BLUE, BLUE_TINT)
    by0, by1 = y_in + c(0.35), top[3] - c(0.35)
    boxes = [
        (c(0.45), c(3.65), [("Recorded", lab, INK), ("prices", lab, INK)]),
        (c(4.45), c(7.65), [("Feed checks", lab, INK), ("bad ticks, gaps", small, INK)]),
        (c(8.45), c(14.25), [("Four models, refitted daily", lab, INK),
                             ("EWMA-Normal \u00b7 EWMA-t", small, INK),
                             ("GARCH-t \u00b7 Realized-CAViaR", small, INK)]),
        (c(15.05), W - c(0.45), [("99% VaR", font(True, 11), WHITE), ("every 15 min", bold_small, WHITE)]),
    ]
    for i, (x0, x1, lines) in enumerate(boxes):
        last = i == len(boxes) - 1
        box(d, (x0, by0, x1, by1), RUST if last else WHITE, RUST if last else BLUE, lines)
        if not last:
            ym = (by0 + by1) // 2
            arrow(d, (x1 + c(0.08), ym), (boxes[i + 1][0] - c(0.08), ym))

    # Evaluation: three questions, scored against the next return
    bottom = (c(0.1), c(4.15), W - c(0.1), H - c(0.1))
    y_in = panel(d, bottom, "Evaluation against the observed next return", RUST, RUST_TINT)
    vx = (boxes[-1][0] + boxes[-1][1]) // 2
    arrow(d, (vx, top[3] + c(0.02)), (vx, bottom[1] - c(0.02)), RUST)
    ey0, ey1 = y_in + c(0.25), bottom[3] - c(0.25)
    items = [("Forecast accuracy", "exceptions and quantile loss"),
             ("Computational cost", "per update and per daily fit"),
             ("Robustness", "clean vs. faulty price feed")]
    gap = c(0.5)
    bw = (bottom[2] - bottom[0] - c(0.7) - 2 * gap) / 3
    for i, (title, sub) in enumerate(items):
        x0 = bottom[0] + c(0.35) + i * (bw + gap)
        box(d, (int(x0), ey0, int(x0 + bw), ey1), WHITE, RUST, [(title, lab, INK), (sub, small, INK)], radius=0.2)

    OUT.parent.mkdir(parents=True, exist_ok=True)
    img.save(OUT, dpi=(DPI, DPI))
    print(f"wrote {OUT} ({W}x{H} px, {W / PX:.1f} x {H / PX:.1f} cm at {DPI} dpi)")


if __name__ == "__main__":
    main()
