"""Builds the A0 banner from the PCS template and the thesis figures.

    python press_release/tools/build_banner.py

Reads  press_release/Banner_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.pptx (official template)
       latex/media/*.pdf                                       (thesis figures)
Writes press_release/Banner_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.pptx

Figures are rasterized with MiKTeX's pdftoppm (path below). Text heights are measured
with the real fonts (Pillow) so that the layout stacks blocks without overflow.
"""
import os
import subprocess
from pathlib import Path

from lxml import etree
from PIL import ImageFont
from pptx import Presentation
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_SHAPE
from pptx.enum.text import MSO_ANCHOR, PP_ALIGN
from pptx.oxml.ns import qn
from pptx.util import Cm, Pt

ROOT = Path(__file__).resolve().parents[2]
TEMPLATE = ROOT / "press_release" / "Banner_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.pptx"
OUT = ROOT / "press_release" / "Banner_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.pptx"
MEDIA = ROOT / "latex" / "media"
BUILD = ROOT / "press_release" / "build"
PDFTOPPM = Path(os.environ["LOCALAPPDATA"]) / "Programs/MiKTeX/miktex/bin/x64/miktex-pdftoppm.exe"
FONTS = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts"

# Palette of the thesis figures (latex/generate_figures.py)
INK, BLUE, RUST = "172C39", "18647E", "A53B24"
BLUE_TINT, RUST_TINT, MUTED = "E8F0F3", "F6E5DF", "4A5A66"

BODY, HEAD = "Arial", "Tahoma"
BODY_PT, SMALL_PT, HEAD_PT = 28, 21, 40
LINE = 1.2                       # line height / font size used for measuring

# Content area of the template (cm): below the "Tema" band, above the member list
X0, X1, Y0, Y1 = 3.7, 71.0, 21.0, 93.3
GAP_COL = 1.6
COL_W = (X1 - X0 - GAP_COL) / 2
COLS = (X0, X0 + COL_W + GAP_COL)
FIG_INSET = 2.4                  # right-column figures are narrower than the column
HEAD_H, AFTER_HEAD, BLOCK_GAP, SECTION_GAP = 2.4, 0.6, 0.5, 1.0


def rgb(h):
    return RGBColor.from_string(h)


# ---------------------------------------------------------------- measuring
_font_cache = {}


def font(name, bold, pt):
    key = (name, bold, pt)
    if key not in _font_cache:
        file = {("Arial", False): "arial.ttf", ("Arial", True): "arialbd.ttf",
                ("Tahoma", False): "tahoma.ttf", ("Tahoma", True): "tahomabd.ttf"}[(name, bold)]
        _font_cache[key] = ImageFont.truetype(str(FONTS / file), size=pt * 10)  # 10 px per pt
    return _font_cache[key]


def lines_needed(text, width_cm, pt, name=BODY, bold=False):
    """Number of wrapped lines for `text` in a box `width_cm` wide."""
    f = font(name, bold, pt)
    max_px = width_cm / 2.54 * 72 * 10            # cm -> pt -> px at 10 px/pt
    lines, cur = 0, ""
    for para in text.split("\n"):
        cur = ""
        for word in para.split(" "):
            trial = (cur + " " + word).strip()
            if f.getlength(trial) <= max_px * 0.97 or not cur:
                cur = trial
            else:
                lines += 1
                cur = word
        lines += 1
    return lines


def text_h(text, width_cm, pt, **kw):
    return lines_needed(text, width_cm, pt, **kw) * pt * LINE / 72 * 2.54


# ---------------------------------------------------------------- drawing
def textbox(slide, x, y, w, h, paras, anchor=MSO_ANCHOR.TOP, name=None):
    """paras: list of (runs, opts); runs: list of (text, {bold, italic, color, pt, font})."""
    tb = slide.shapes.add_textbox(Cm(x), Cm(y), Cm(w), Cm(h))
    if name:
        tb.name = name
    tf = tb.text_frame
    tf.word_wrap = True
    tf.margin_left = tf.margin_right = tf.margin_top = tf.margin_bottom = 0
    tf.vertical_anchor = anchor
    for i, (runs, opts) in enumerate(paras):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = opts.get("align", PP_ALIGN.LEFT)
        if opts.get("space_after"):
            p.space_after = Pt(opts["space_after"])
        if opts.get("bullet"):
            pPr = p._p.get_or_add_pPr()
            pPr.set("marL", str(int(Cm(1.1))))
            pPr.set("indent", str(int(-Cm(1.1))))
            bu_clr = etree.SubElement(pPr, qn("a:buClr"))
            etree.SubElement(bu_clr, qn("a:srgbClr")).set("val", opts.get("bullet_color", BLUE))
            etree.SubElement(pPr, qn("a:buFont")).set("typeface", "Arial")
            etree.SubElement(pPr, qn("a:buChar")).set("char", "\u2022")
        for text, st in runs:
            r = p.add_run()
            r.text = text
            f = r.font
            f.name = st.get("font", BODY)
            f.size = Pt(st.get("pt", BODY_PT))
            f.bold = st.get("bold", False)
            f.italic = st.get("italic", False)
            f.color.rgb = rgb(st.get("color", INK))
    return tb


def plain(text, **st):
    return [(text, st)]


def rect(slide, x, y, w, h, fill, shape=MSO_SHAPE.ROUNDED_RECTANGLE, radius=0.12, name=None):
    s = slide.shapes.add_shape(shape, Cm(x), Cm(y), Cm(w), Cm(h))
    s.fill.solid()
    s.fill.fore_color.rgb = rgb(fill)
    s.line.fill.background()
    s.shadow.inherit = False
    if shape == MSO_SHAPE.ROUNDED_RECTANGLE:
        s.adjustments[0] = radius
    if name:
        s.name = name
    return s


def header(slide, x, y, title):
    s = rect(slide, x, y, COL_W, HEAD_H, BLUE, radius=0.25, name=f"Header: {title}")
    tf = s.text_frame
    tf.margin_left = Cm(0.8)
    tf.margin_top = tf.margin_bottom = 0
    tf.vertical_anchor = MSO_ANCHOR.MIDDLE
    p = tf.paragraphs[0]
    p.alignment = PP_ALIGN.LEFT
    r = p.add_run()
    r.text = title
    r.font.name, r.font.size, r.font.bold = HEAD, Pt(HEAD_PT), True
    r.font.color.rgb = rgb("FFFFFF")
    return y + HEAD_H + AFTER_HEAD


def para_block(slide, x, y, w, text, pt=BODY_PT, bullet=False, name=None, **st):
    items = text if isinstance(text, list) else [text]
    h = sum(text_h(t, w - (1.1 if bullet else 0), pt) for t in items) + 0.35 * (len(items) - 1)
    paras = [(plain(t, pt=pt, **st), {"bullet": bullet, "space_after": 10}) for t in items]
    textbox(slide, x, y, w, h, paras, name=name)
    return y + h


def rich_block(slide, x, y, w, paras_spec, pt=BODY_PT, bullet=False, name=None):
    """paras_spec: list of run lists [(text, style), ...]."""
    plain_texts = ["".join(t for t, _ in runs) for runs in paras_spec]
    h = sum(text_h(t, w - (1.1 if bullet else 0), pt) for t in plain_texts) + 0.35 * (len(paras_spec) - 1)
    paras = [([(t, {"pt": pt, **s}) for t, s in runs], {"bullet": bullet, "space_after": 10}) for runs in paras_spec]
    textbox(slide, x, y, w, h, paras, name=name)
    return y + h


def raster(name, dpi=450):
    BUILD.mkdir(parents=True, exist_ok=True)
    out = BUILD / name
    png = out.with_suffix(".png")
    if not png.exists() or png.stat().st_mtime < (MEDIA / f"{name}.pdf").stat().st_mtime:
        subprocess.run([str(PDFTOPPM), "-r", str(dpi), "-png", "-singlefile",
                        str(MEDIA / f"{name}.pdf"), str(out)], check=True, capture_output=True)
    return png


def figure(slide, x, y, w, name, caption, alt):
    png = raster(name)
    from PIL import Image
    with Image.open(png) as im:
        ar = im.height / im.width
    h = w * ar
    pic = slide.shapes.add_picture(str(png), Cm(x), Cm(y), Cm(w), Cm(h))
    pic.name = f"Figure: {name}"
    pic._element.nvPicPr.cNvPr.set("descr", alt)
    y += h + 0.3
    cap_h = text_h(caption, w, SMALL_PT)
    textbox(slide, x, y, w, cap_h, [(plain(caption, pt=SMALL_PT, italic=True, color=MUTED), {})])
    return y + cap_h


# ---------------------------------------------------------------- template fields
def fill_template(slide):
    by_text = {}
    for sh in slide.shapes:
        if sh.has_text_frame:
            by_text.setdefault(sh.text_frame.text.strip(), []).append(sh)

    # Tema: the thesis title, two lines inside the band
    tema = by_text["Digite o tema aqui!"][0]
    tf = tema.text_frame
    tema.top, tema.height = Cm(16.1), Cm(3.6)
    tf.word_wrap = True
    tf.vertical_anchor = MSO_ANCHOR.MIDDLE
    run = tf.paragraphs[0].runs[0]
    run.text = "Intraday Value at Risk for Equities: Model Comparison and Risk Engine Evaluation"
    run.font.size = Pt(42)

    # Members: one per line (the template has three "- " runs in one paragraph)
    members = by_text["-  -  -"][0] if "-  -  -" in by_text else next(
        sh for sh in slide.shapes if sh.has_text_frame and sh.text_frame.text.replace("\n", "").replace(" ", "") == "---")
    members.width = Cm(40)
    names = ["Gabriel Corteletti Prezotti Palassi", "Gustavo Hess Vaz de Lima", "Gustavo Scardino"]
    paras = members.text_frame.paragraphs
    runs = [r for p in paras for r in p.runs]
    for r, n in zip(runs, names):
        r.text = "- " + n
    _fix_line_breaks(members)

    # Advisor; drop the co-advisor line and its label
    advisor_boxes = by_text["- (Prof. Dr. /Profa. Dra.)"]
    advisor_boxes.sort(key=lambda s: s.top)
    advisor_boxes[0].left, advisor_boxes[0].width = Cm(19.8), Cm(30)
    advisor_boxes[0].text_frame.paragraphs[0].runs[0].text = "Prof. Dr. Reginaldo Arakaki"
    for extra in advisor_boxes[1:]:
        extra._element.getparent().remove(extra._element)
    label = next(sh for sh in slide.shapes if sh.has_text_frame and "Orientador" in sh.text_frame.text)
    for p in list(label.text_frame.paragraphs)[1:]:
        p._p.getparent().remove(p._p)
    # the label may hold the co-advisor text as extra runs after a line break
    p0 = label.text_frame.paragraphs[0]
    keep = True
    for child in list(p0._p):
        if child.tag == qn("a:br"):
            keep = False
        if not keep and child.tag in (qn("a:br"), qn("a:r")):
            p0._p.remove(child)

    # Footer side by side, as in the course examples: advisor on the left, members on the right
    members_label = next(sh for sh in slide.shapes if sh.has_text_frame and sh.text_frame.text.strip() == "Integrantes:")
    advisor = advisor_boxes[0]
    label.left, label.top, label.width = Cm(1.6), Cm(100.0), Cm(17.6)
    label.text_frame.word_wrap = False
    advisor.left, advisor.top, advisor.width = Cm(19.6), Cm(100.25), Cm(17.0)
    members_label.left, members_label.top = Cm(39.0), Cm(98.2)
    members.left, members.top, members.width = Cm(47.6), Cm(97.75), Cm(24.0)


def _fix_line_breaks(shape):
    """Members box: make sure each name sits on its own line (keeps the template's breaks)."""
    for p in shape.text_frame.paragraphs:
        for r in p.runs:
            r.text = r.text.strip()


# ---------------------------------------------------------------- content
def left_column(s):
    x, w = COLS[0], COL_W
    y = Y0

    y = header(s, x, y, "Motivation")
    y = rich_block(s, x, y, w, [
        [("A trader or risk analyst holding a stock needs to know how much the position could lose "
          "over the next 15 minutes. ", {}),
         ("Value at Risk (VaR)", {"bold": True, "color": BLUE}),
         (" is that loss threshold: at 99% confidence, losses should exceed it in only 1% of intervals.", {})],
        [("Intraday, volatility shifts through the session, quotes can be wrong, and each forecast must be "
          "ready before the next price arrives.", {})],
    ], name="Motivation text")
    y += BLOCK_GAP
    y = figure(s, x + 3.5, y, w - 7, "var-threshold",
               "A 15-minute VaR of BRL 49.50 on a BRL 4,950 position: a loss of BRL 60 is an exception.",
               "Position value from 11:00 to 11:15 with three outcomes; the one below the threshold is a VaR exception.")
    y += SECTION_GAP

    y = header(s, x, y, "Objective")
    y = rich_block(s, x, y, w, [
        [("Build a ", {}), ("C++ replay engine", {"bold": True, "color": BLUE}),
         (" and use it to compare four 99% VaR models for single stocks on the ", {}),
         ("same 15-minute targets", {"bold": True, "color": BLUE}), (", measuring:", {})],
    ])
    y += 0.3
    y = rich_block(s, x, y, w, [
        [("Forecast accuracy", {"bold": True}), (" (coverage and quantile loss)", {})],
        [("Computational cost", {"bold": True}), (" (per update and per daily fit)", {})],
        [("Robustness", {"bold": True}), (" to missing, late and erroneous prices", {})],
    ], bullet=True)
    y += SECTION_GAP

    y = header(s, x, y, "The four models")
    cw, ch, cg = (w - 1.0) / 2, 6.6, 1.0
    cards = [
        ("EWMA-Normal", "RiskMetrics-style volatility, Normal tail", "h\u209c\u208a\u2081 = \u03bb h\u209c + (1 \u2212 \u03bb) x\u209c\u00b2", BLUE, BLUE_TINT),
        ("EWMA-t", "Same variance, Student-t tail", "q = \u03c3 \u00b7 z(\u03bd)", BLUE, BLUE_TINT),
        ("GARCH-t", "Shock and memory weighted apart", "h\u209c\u208a\u2081 = \u03c9 + a x\u209c\u00b2 + b h\u209c", BLUE, BLUE_TINT),
        ("Realized-CAViaR", "Forecasts the 1% quantile directly", "q\u209c\u208a\u2081 = \u03b2\u2080 + \u03b2\u2081q\u209c + \u03b2\u2082|R\u209c| + \u03b2\u2083\u221aRV\u209c", RUST, RUST_TINT),
    ]
    for i, (name, desc, eq, color, tint) in enumerate(cards):
        cx = x + (i % 2) * (cw + cg)
        cy = y + (i // 2) * (ch + 0.8)
        rect(s, cx, cy, cw, ch, tint, radius=0.08, name=f"Card: {name}")
        textbox(s, cx + 0.7, cy + 0.6, cw - 1.2, ch - 1.2, [
            (plain(name, pt=32, bold=True, color=color), {"space_after": 6}),
            (plain(desc, pt=24, color=INK), {"space_after": 12}),
            (plain(eq, pt=25, font="Cambria Math", color=INK), {}),
        ], name=f"Card text: {name}")
    y += 2 * ch + 0.8
    y += 0.4
    y = para_block(s, x, y, w, "The first three forecast volatility and scale a tail quantile; "
                   "Realized-CAViaR uses the last hour's net return R and realized variance RV.", pt=SMALL_PT,
                   color=MUTED, italic=True)
    y += SECTION_GAP

    y = header(s, x, y, "Method")
    steps = [("Recorded prices", BLUE), ("Feed checks", BLUE), ("4 models update", BLUE),
             ("Quantile \u2192 VaR", BLUE), ("Score vs. next return", RUST)]
    sw, ag = 5.3, 1.6
    sw = (w - ag * (len(steps) - 1)) / len(steps)
    for i, (label, color) in enumerate(steps):
        sx = x + i * (sw + ag)
        b = rect(s, sx, y, sw, 3.6, color, radius=0.15, name=f"Step: {label}")
        tf = b.text_frame
        tf.word_wrap = True
        tf.margin_left = tf.margin_right = Cm(0.25)
        tf.vertical_anchor = MSO_ANCHOR.MIDDLE
        p = tf.paragraphs[0]
        p.alignment = PP_ALIGN.CENTER
        r = p.add_run()
        r.text = label
        r.font.name, r.font.size, r.font.bold = BODY, Pt(21), True
        r.font.color.rgb = rgb("FFFFFF")
        if i < len(steps) - 1:
            a = s.shapes.add_shape(MSO_SHAPE.RIGHT_ARROW, Cm(sx + sw + 0.3), Cm(y + 1.3), Cm(ag - 0.6), Cm(1.0))
            a.fill.solid()
            a.fill.fore_color.rgb = rgb(MUTED)
            a.line.fill.background()
            a.shadow.inherit = False
    y += 3.6 + 0.8
    y = rich_block(s, x, y, w, [
        [("Data: ", {"bold": True}), ("15 simulated stocks (150 sessions) and 15 B3 stocks (87 sessions), 15-minute bars.", {})],
        [("Calibration: ", {"bold": True}), ("daily refit on the previous 40 sessions; every model forecasts the same targets.", {})],
        [("Scoring: ", {"bold": True}), ("exception rate, Kupiec and Christoffersen tests, quantile loss, Diebold\u2013Mariano with Holm correction.", {})],
    ], bullet=True)
    return y


def right_column(s):
    x, w = COLS[1], COL_W
    y = Y0

    y = header(s, x, y, "Results: forecast accuracy")
    stats = [("1.00%", "GARCH-t exception rate, simulated (target 1%)"),
             ("13 / 15", "stocks where Kupiec rejects EWMA-Normal"),
             ("3 of 6", "model pairs with different loss on B3")]
    bw = (w - 2 * 0.8) / 3
    bh = 5.6
    for i, (num, label) in enumerate(stats):
        bx = x + i * (bw + 0.8)
        rect(s, bx, y, bw, bh, BLUE_TINT, radius=0.08, name=f"Stat: {num}")
        textbox(s, bx + 0.5, y + 0.5, bw - 1.0, bh - 1.0, [
            (plain(num, pt=54, bold=True, color=BLUE), {"align": PP_ALIGN.CENTER, "space_after": 4}),
            (plain(label, pt=20, color=INK), {"align": PP_ALIGN.CENTER}),
        ], name=f"Stat text: {num}")
    y += bh + BLOCK_GAP
    y = figure(s, x + FIG_INSET, y, w - 2 * FIG_INSET, "forecast-quality",
               "Pooled exception rates (dashed line: 1% target) and mean quantile loss per model.",
               "Dot plot of exception rate and mean quantile loss for the four models on simulated and B3 data.")
    y += 0.4
    y = rich_block(s, x, y, w, [
        [("GARCH-t", {"bold": True, "color": BLUE}),
         (" had the lowest loss on both datasets. The Student-t tail alone (EWMA-t vs. EWMA-Normal) "
          "cut exceptions and loss.", {})],
    ])
    y += SECTION_GAP

    y = header(s, x, y, "Computational cost")
    y = figure(s, x + FIG_INSET, y, w - 2 * FIG_INSET, "computational-cost",
               "Mean time per forecast step and median daily fit on one simulated stock (XPET3).",
               "Model-stage time per forecast in nanoseconds and daily calibration time in milliseconds per model.")
    y += 0.4
    y = rich_block(s, x, y, w, [
        [("Realized-CAViaR", {"bold": True, "color": RUST}),
         (" updates fastest (10.5 ns, 40 bytes of state) but takes longest to refit (21.7 ms). "
          "All four are far within a 15-minute budget.", {})],
    ])
    y += SECTION_GAP

    y = header(s, x, y, "Robustness to feed faults")
    y = figure(s, x + FIG_INSET, y, w - 2 * FIG_INSET, "feed-robustness",
               "Share of forecasts whose VaR changed by more than 5% (dashed line: tolerance).",
               "Bar chart of the share of forecasts affected by feed faults for each model and scenario.")
    y += 0.4
    y = rich_block(s, x, y, w, [
        [("Every model exceeded the tolerance. ", {"bold": True}),
         ("GARCH-t changed least; Realized-CAViaR, built on the last hour of prices, changed most (22.5%).", {})],
    ])
    y += SECTION_GAP

    y = header(s, x, y, "Conclusions")
    y = rich_block(s, x, y, w, [
        [("GARCH-t gave the most accurate forecasts; its gap to Realized-CAViaR was not significant.", {})],
        [("Cost does not decide the choice: updates take nanoseconds, fits milliseconds.", {})],
        [("Next: finer price data for realized measures and a live feed.", {})],
    ], bullet=True)
    return y


def main():
    prs = Presentation(str(TEMPLATE))
    slide = prs.slides[0]
    fill_template(slide)
    yl = left_column(slide)
    yr = right_column(slide)
    prs.save(str(OUT))
    print(f"left column ends at {yl:.1f} cm, right at {yr:.1f} cm (limit {Y1} cm)")
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
