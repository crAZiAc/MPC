#!/usr/bin/env python3
"""make_skin.py - draws Hoover's 80s-polysynth panel skin (an homage to the Alpha Juno-2 era look).

Writes into plugins/Hoover/assets/ (build.py copies assets/ into "Plugin Skins/"):
  bg_osc.png, bg_pitch.png, bg_filter.png, bg_amp.png, bg_out.png   1280 x 628 page backgrounds
  knob_uni.png, knob_bi.png    90 x 90 film strips, 127 frames  (replace the UI kit's knobs)
  fader_h_uni.png              248 x 36 film strip, 127 frames (replaces the UI kit's fader)

The film strips keep the kit's file names, sizes and frame counts, so tools/gen_ui.py lays the page out
exactly as before; only the pictures change. The backgrounds are drawn around gen_ui.py's 4 x 4 slot grid
(SLOT_X / SLOT_Y below must match tools/gen_ui.py) and must match the page order and rows in ui.json.

  python plugins/Hoover/skin/make_skin.py            # assets + skin/preview.png
  python plugins/Hoover/skin/make_skin.py --pages    # also full-size per-page previews in build/skin-preview/

The preview composites the controls at their default values from build/params.json (run a build first);
it approximates the MPC's own label fonts, so text there is close but not exact.

Needs Pillow. Uses Bahnschrift (Windows) when present, else Arial Bold / DejaVu Sans; the committed PNGs are
what ships, so regenerating on another machine may change the lettering slightly.
SPDX-License-Identifier: MIT
"""

import argparse
import json
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)

# --- geometry from tools/gen_ui.py -------------------------------------------------------------
SLOT_X = [23, 343, 663, 983]
SLOT_Y = [45, 196, 346, 497]
SLOT_W, SLOT_H = 278, 107
W, H = 1280, 628
FRAME_PAD = 16          # our section frame sits 6 px outside the MPC's Q-Link rectangle (pad 10)
GAP_X = [322, 642, 962]  # centres of the gaps between slot columns
BAND_Y = 336            # top of the lower "front panel" band (below row 1 on every page)

S = 2                   # supersampling for the page art

# --- palette -----------------------------------------------------------------------------------
PANEL = (19, 19, 19)
STRIPE = (22, 22, 22)
BAND = (26, 26, 26)
LINE = (206, 206, 206)
LINE_DIM = (60, 60, 60)
WHITE = (238, 238, 238)
GREY = (150, 150, 150)
GREY_DIM = (105, 105, 105)
ACCENT = (236, 90, 43)          # red-orange: value arcs, fader fill, curves, focus ring
LED_ON = (255, 62, 30)
LED_OFF = (64, 22, 14)
LCD_TOP, LCD_BOT = (178, 192, 86), (148, 164, 60)
LCD_DOT_OFF = (156, 171, 68)
LCD_DOT_ON = (34, 44, 14)

# --- pages: must follow ui.json (order, rows, empty slots) --------------------------------------
PAGES = [
    {"key": "osc", "name": "OSC", "led": 0,
     "rows": ["DCO  \u00b7  WAVEFORM MIX", "PULSE WIDTH  \u00b7  NOISE"],
     "plate": (1, 3), "lcd": "DCO  SAW+PLS+SUB"},
    {"key": "pitch", "name": "PITCH", "led": 1,
     "rows": ["PITCH BEND  \u00b7  PORTAMENTO"], "diagram": "bend", "lcd": "PITCH BEND+GLIDE"},
    {"key": "filter", "name": "FILTER", "led": 2,
     "rows": ["VCF  \u00b7  LOW PASS", "VCF ENVELOPE"], "lcd": "VCF LOWPASS 12DB"},
    {"key": "amp", "name": "AMP", "led": 3,
     "rows": ["VCA ENVELOPE"], "diagram": "adsr", "lcd": "VCA ENVELOPE"},
    {"key": "out", "name": "OUT", "led": 4,
     "rows": ["CHORUS  \u00b7  STEREO", "LFO  \u00b7  OUTPUT"], "lcd": "CHORUS  STEREO"},
]
LED_LABELS = ["DCO", "PITCH", "VCF", "VCA", "CHORUS"]
LCD_LINE1 = "HOOVER   6-VOICE"
CREDIT = ("Shout out to Eric Persing, who was the originator of the Alpha Juno sound "
          "that this is based upon.")

# --- fonts -------------------------------------------------------------------------------------
_FONT_CACHE = {}


def font(size, variation="Regular"):
    key = (size, variation)
    if key in _FONT_CACHE:
        return _FONT_CACHE[key]
    f = None
    for path in (r"C:\Windows\Fonts\bahnschrift.ttf", "/Library/Fonts/Bahnschrift.ttf"):
        if os.path.isfile(path):
            f = ImageFont.truetype(path, size)
            try:
                f.set_variation_by_name(variation)
            except Exception:
                pass
            break
    if f is None:
        bold = "Bold" in variation or "SemiBold" in variation
        for path in ((r"C:\Windows\Fonts\arialbd.ttf" if bold else r"C:\Windows\Fonts\arial.ttf"),
                     "/usr/share/fonts/truetype/dejavu/DejaVuSans%s.ttf" % ("-Bold" if bold else ""),
                     "/System/Library/Fonts/Helvetica.ttc"):
            if os.path.isfile(path):
                f = ImageFont.truetype(path, size)
                break
    if f is None:
        f = ImageFont.load_default()
    _FONT_CACHE[key] = f
    return f


def ui_font(size, bold=False):
    """Stand-in for the MPC's label font in previews only."""
    for path in ((r"C:\Windows\Fonts\segoeuib.ttf" if bold else r"C:\Windows\Fonts\segoeui.ttf"),
                 r"C:\Windows\Fonts\arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        if os.path.isfile(path):
            return ImageFont.truetype(path, size)
    return ImageFont.load_default()


def text_w(s, f, spacing=0.0):
    return sum(f.getlength(c) for c in s) + spacing * max(0, len(s) - 1)


def draw_text(d, x, y, s, f, fill, spacing=0.0, align="left"):
    """Letter-spaced text; (x, y) is the top of the capitals (align: left / center / right of x)."""
    w = text_w(s, f, spacing)
    if align == "center":
        x -= w / 2
    elif align == "right":
        x -= w
    top = f.getbbox("H")[1]
    for c in s:
        d.text((x, y - top), c, font=f, fill=fill)
        x += f.getlength(c) + spacing
    return w


# --- 5 x 7 dot-matrix font for the LCD (HD44780 style) -------------------------------------------
GLYPHS = {
    "A": "01110 10001 10001 10001 11111 10001 10001", "B": "11110 10001 10001 11110 10001 10001 11110",
    "C": "01110 10001 10000 10000 10000 10001 01110", "D": "11100 10010 10001 10001 10001 10010 11100",
    "E": "11111 10000 10000 11110 10000 10000 11111", "F": "11111 10000 10000 11110 10000 10000 10000",
    "G": "01110 10001 10000 10111 10001 10001 01111", "H": "10001 10001 10001 11111 10001 10001 10001",
    "I": "01110 00100 00100 00100 00100 00100 01110", "J": "00111 00010 00010 00010 00010 10010 01100",
    "K": "10001 10010 10100 11000 10100 10010 10001", "L": "10000 10000 10000 10000 10000 10000 11111",
    "M": "10001 11011 10101 10101 10001 10001 10001", "N": "10001 10001 11001 10101 10011 10001 10001",
    "O": "01110 10001 10001 10001 10001 10001 01110", "P": "11110 10001 10001 11110 10000 10000 10000",
    "Q": "01110 10001 10001 10001 10101 10010 01101", "R": "11110 10001 10001 11110 10100 10010 10001",
    "S": "01111 10000 10000 01110 00001 00001 11110", "T": "11111 00100 00100 00100 00100 00100 00100",
    "U": "10001 10001 10001 10001 10001 10001 01110", "V": "10001 10001 10001 10001 10001 01010 00100",
    "W": "10001 10001 10001 10101 10101 10101 01010", "X": "10001 10001 01010 00100 01010 10001 10001",
    "Y": "10001 10001 10001 01010 00100 00100 00100", "Z": "11111 00001 00010 00100 01000 10000 11111",
    "0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110",
    "2": "01110 10001 00001 00010 00100 01000 11111", "3": "11111 00010 00100 00010 00001 10001 01110",
    "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
    "6": "00110 01000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 01000 01000 01000",
    "8": "01110 10001 10001 01110 10001 10001 01110", "9": "01110 10001 10001 01111 00001 00010 01100",
    "-": "00000 00000 00000 11111 00000 00000 00000", "+": "00000 00100 00100 11111 00100 00100 00000",
    ".": "00000 00000 00000 00000 00000 01100 01100", ":": "00000 01100 01100 00000 01100 01100 00000",
    "/": "00000 00001 00010 00100 01000 10000 00000", ">": "01000 00100 00010 00001 00010 00100 01000",
    " ": "00000 00000 00000 00000 00000 00000 00000",
}
DOT, DOT_PITCH, CHAR_PITCH, LINE_GAP = 3, 4, 24, 8   # 1x pixels


# --- helpers -----------------------------------------------------------------------------------
def sc(v):
    return int(round(v * S))


def rect(d, x0, y0, x1, y1, **kw):
    d.rectangle([sc(x0), sc(y0), sc(x1), sc(y1)], **kw)


def line(d, pts, fill, width=1):
    d.line([(sc(x), sc(y)) for x, y in pts], fill=fill, width=max(1, sc(width)), joint="curve")


def dashed(d, x0, y0, x1, y1, fill, width=1, dash=6, gap=5):
    length = math.hypot(x1 - x0, y1 - y0)
    if length == 0:
        return
    ux, uy = (x1 - x0) / length, (y1 - y0) / length
    t = 0.0
    while t < length:
        t2 = min(t + dash, length)
        line(d, [(x0 + ux * t, y0 + uy * t), (x0 + ux * t2, y0 + uy * t2)], fill, width)
        t += dash + gap


def arrow_head(d, x, y, direction, fill, size=7):
    dirs = {"up": (0, -1), "down": (0, 1), "left": (-1, 0), "right": (1, 0)}
    dx, dy = dirs[direction]
    px, py = -dy, dx
    pts = [(x, y), (x - dx * size + px * size * 0.55, y - dy * size + py * size * 0.55),
           (x - dx * size - px * size * 0.55, y - dy * size - py * size * 0.55)]
    d.polygon([(sc(a), sc(b)) for a, b in pts], fill=fill)


def pinstripe_base():
    img = Image.new("RGB", (W, H), PANEL)
    d = ImageDraw.Draw(img)
    for y in range(0, H, 3):
        d.line([(0, y), (W, y)], fill=STRIPE)
    return img


# --- page parts --------------------------------------------------------------------------------
def section_frame(d, row, title, f_title):
    x0, x1 = SLOT_X[0] - FRAME_PAD, SLOT_X[3] + SLOT_W + FRAME_PAD
    y0, y1 = SLOT_Y[row] - FRAME_PAD, SLOT_Y[row] + SLOT_H + FRAME_PAD
    rect(d, x0, y0, x1, y1, outline=LINE, width=sc(2))
    # Column separators.
    for gx in GAP_X:
        line(d, [(gx, y0 + 18), (gx, y1 - 18)], LINE_DIM, 1)
    # Title breaking the top line, silkscreen style.
    tw = text_w(title, f_title, sc(2.5)) / S     # canvas pixels -> 1x
    tx = x0 + 22
    rect(d, tx - 9, y0 - 10, tx + tw + 9, y0 + 10, fill=PANEL)
    draw_text(d, sc(tx), sc(y0 - 7), title, f_title, WHITE, spacing=sc(2.5))


def plate(d, row, col):
    """Fills an empty slot with a small engraved-style plate."""
    x0, y0 = SLOT_X[col] + 18, SLOT_Y[row] + 14
    x1, y1 = SLOT_X[col] + SLOT_W - 18, SLOT_Y[row] + SLOT_H - 14
    rect(d, x0, y0, x1, y1, outline=LINE_DIM, width=sc(1))
    cx = (x0 + x1) / 2
    draw_text(d, sc(cx), sc(y0 + 18), "OSCILLATOR STACK", font(sc(14), "SemiBold"), GREY, sc(2), "center")
    draw_text(d, sc(cx), sc(y0 + 44), "3 \u00d7 SAW + PULSE + SUB", font(sc(15), "Regular"), GREY_DIM, sc(1), "center")


def diagram_bend(d):
    f = font(sc(13), "SemiBold")
    # Pitch bend into the note (under Pitch Bend + Bend Time).
    base, top = 292, 212
    x_start, x_end = 92, 590
    dashed(d, 70, base, 600, base, GREY_DIM, 1)
    draw_text(d, sc(600), sc(base + 8), "NOTE", f, GREY, sc(1.5), "right")
    pts = []
    for i in range(0, 201):
        x = x_start + (x_end - x_start) * i / 200
        pts.append((x, base - (base - top) * math.exp(-(x - x_start) / 85.0)))
    line(d, pts, ACCENT, 3)
    line(d, [(x_start - 18, base), (x_start - 18, top + 8)], LINE, 1.5)
    arrow_head(d, x_start - 18, top, "up", LINE)
    draw_text(d, sc(x_start - 30), sc(top - 26), "PITCH BEND", f, WHITE, sc(2))
    span_y = 310
    line(d, [(x_start + 6, span_y), (x_start + 250, span_y)], LINE, 1.5)
    arrow_head(d, x_start, span_y, "left", LINE)
    arrow_head(d, x_start + 256, span_y, "right", LINE)
    rect(d, x_start + 78, span_y - 8, x_start + 178, span_y + 8, fill=PANEL)
    draw_text(d, sc(x_start + 128), sc(span_y - 5), "BEND TIME", f, WHITE, sc(2), "center")

    # Portamento between two notes (under Glide + Bend Rng).
    lo, hi = 292, 220
    pts = [(690, lo), (820, lo)]
    for i in range(1, 121):
        t = i / 120
        pts.append((820 + 190 * t, lo - (lo - hi) * (1 - math.exp(-4.5 * t)) / (1 - math.exp(-4.5))))
    pts.append((1230, hi))
    line(d, pts, ACCENT, 3)
    dashed(d, 820, 196, 820, 300, GREY_DIM, 1)
    dashed(d, 1010, 196, 1010, 300, GREY_DIM, 1)
    draw_text(d, sc(755), sc(lo + 8), "NOTE 1", f, GREY, sc(1.5), "center")
    draw_text(d, sc(1120), sc(hi - 22), "NOTE 2", f, GREY, sc(1.5), "center")
    line(d, [(826, 310), (1004, 310)], LINE, 1.5)
    arrow_head(d, 820, 310, "left", LINE)
    arrow_head(d, 1010, 310, "right", LINE)
    rect(d, 878, 302, 952, 318, fill=PANEL)
    draw_text(d, sc(915), sc(305), "GLIDE", f, WHITE, sc(2), "center")


def diagram_adsr(d):
    f = font(sc(13), "SemiBold")
    base, top, sus = 300, 200, 246
    x0, xa, xd, xs, xr = 40, GAP_X[0], GAP_X[1], GAP_X[2], 1240
    line(d, [(x0, base), (xr, base)], LINE_DIM, 1)
    pts = []
    k = 3.0
    for i in range(0, 101):
        t = i / 100
        pts.append((x0 + (xa - x0) * t, base - (base - top) * (1 - math.exp(-k * t)) / (1 - math.exp(-k))))
    for i in range(1, 101):
        t = i / 100
        pts.append((xa + (xd - xa) * t, sus + (top - sus) * math.exp(-4.0 * t)))
    pts.append((xs, sus))
    for i in range(1, 101):
        t = i / 100
        pts.append((xs + (xr - xs) * t, sus + (base - sus) * (1 - math.exp(-4.0 * t)) / (1 - math.exp(-4.0))))
    line(d, pts, ACCENT, 3)
    for gx in (xa, xd, xs):
        dashed(d, gx, 192, gx, base, GREY_DIM, 1)
    for label, a, b in (("ATTACK", x0, xa), ("DECAY", xa, xd), ("SUSTAIN", xd, xs), ("RELEASE", xs, xr)):
        draw_text(d, sc((a + b) / 2), sc(base + 9), label, f, WHITE, sc(2.5), "center")


def lcd(d, x, y, line1, line2):
    """A 16 x 2 character LCD with its bezel; (x, y) = top-left of the bezel."""
    cols, pad, bez = 16, 14, 14
    sw = cols * CHAR_PITCH - (CHAR_PITCH - 5 * DOT_PITCH) + 2 * pad
    sh = 2 * 7 * DOT_PITCH + LINE_GAP + 2 * pad
    # Bezel.
    d.rounded_rectangle([sc(x), sc(y), sc(x + sw + 2 * bez), sc(y + sh + 2 * bez)], radius=sc(6), fill=(6, 6, 6),
                        outline=(48, 48, 48), width=sc(1))
    sx, sy = x + bez, y + bez
    # Screen with a vertical backlight gradient.
    for i in range(sc(sh)):
        t = i / max(1, sc(sh) - 1)
        c = tuple(int(LCD_TOP[k] + (LCD_BOT[k] - LCD_TOP[k]) * t) for k in range(3))
        d.line([(sc(sx), sc(sy) + i), (sc(sx + sw), sc(sy) + i)], fill=c)
    for li, text in enumerate((line1, line2)):
        text = text.upper().ljust(cols)[:cols]
        for ci, ch in enumerate(text):
            rows = GLYPHS.get(ch, GLYPHS[" "]).split()
            cx0 = sx + pad + ci * CHAR_PITCH
            cy0 = sy + pad + li * (7 * DOT_PITCH + LINE_GAP)
            for r, bits in enumerate(rows):
                for c, bit in enumerate(bits):
                    px, py = cx0 + c * DOT_PITCH, cy0 + r * DOT_PITCH
                    d.rectangle([sc(px), sc(py), sc(px + DOT) - 1, sc(py + DOT) - 1],
                                fill=LCD_DOT_ON if bit == "1" else LCD_DOT_OFF)
    return sw + 2 * bez, sh + 2 * bez


def data_dial(d, cx, cy, r):
    f = font(sc(13), "SemiBold")
    # Scale ticks.
    for i in range(31):
        a = math.radians(-150 + 300 * i / 30 - 90)
        r0 = r + 8
        r1 = r + (16 if i % 5 == 0 else 12)
        line(d, [(cx + r0 * math.cos(a), cy + r0 * math.sin(a)), (cx + r1 * math.cos(a), cy + r1 * math.sin(a))],
             GREY_DIM if i % 5 else GREY, 1.5)
    # Knurled skirt.
    d.ellipse([sc(cx - r), sc(cy - r), sc(cx + r), sc(cy + r)], fill=(12, 12, 12))
    for i in range(96):
        a = 2 * math.pi * i / 96
        line(d, [(cx + (r - 13) * math.cos(a), cy + (r - 13) * math.sin(a)),
                 (cx + (r - 1) * math.cos(a), cy + (r - 1) * math.sin(a))], (44, 44, 44), 1.6)
    # Concave face: lighter rim, darker centre.
    rf = r - 15
    for i in range(sc(rf), 0, -1):
        t = i / sc(rf)
        v = int(17 + 24 * t ** 2)
        d.ellipse([sc(cx) - i, sc(cy) - i, sc(cx) + i, sc(cy) + i], fill=(v, v, v))
    d.ellipse([sc(cx - rf), sc(cy - rf), sc(cx + rf), sc(cy + rf)], outline=(70, 70, 70), width=sc(1))
    # Finger dimple and index.
    a = math.radians(-35 - 90)
    dx, dy = cx + (rf - 22) * math.cos(a), cy + (rf - 22) * math.sin(a)
    d.ellipse([sc(dx - 9), sc(dy - 9), sc(dx + 9), sc(dy + 9)], fill=(14, 14, 14), outline=(56, 56, 56), width=sc(1))
    line(d, [(cx + (r - 12) * math.cos(a), cy + (r - 12) * math.sin(a)),
             (cx + (r - 1) * math.cos(a), cy + (r - 1) * math.sin(a))], WHITE, 3)
    draw_text(d, sc(cx), sc(cy + r + 22), "DATA ENTRY", f, GREY, sc(3), "center")


def leds(d, glow, lit):
    f = font(sc(13), "SemiBold")
    xs = [470 + 85 * i for i in range(5)]
    for i, (x, label) in enumerate(zip(xs, LED_LABELS)):
        y = 524
        on = (i == lit)
        rect(d, x - 12, y, x + 12, y + 9, fill=LED_ON if on else LED_OFF, outline=(10, 10, 10), width=sc(1))
        if on:
            rect(d, x - 10, y + 1, x + 10, y + 3, fill=(255, 150, 110))
            glow.ellipse([sc(x - 26), sc(y - 10), sc(x + 26), sc(y + 19)], fill=(255, 70, 30, 120))
        draw_text(d, sc(x), sc(y + 19), label, f, WHITE if on else GREY, sc(2), "center")


def band(d, glow, page):
    rect(d, 0, BAND_Y, W, H, fill=BAND)
    line(d, [(0, BAND_Y), (W, BAND_Y)], (64, 64, 64), 1)
    line(d, [(0, BAND_Y + 3), (W, BAND_Y + 3)], ACCENT, 2)
    # Name plate.
    draw_text(d, sc(38), sc(368), "HOOVER", font(sc(84), "Bold"), WHITE, sc(5))
    draw_text(d, sc(40), sc(446), "crAZiAc", font(sc(26), "SemiBold"), ACCENT, sc(2))
    line(d, [(40, 486), (404, 486)], LINE_DIM, 1)
    draw_text(d, sc(40), sc(498), "PROGRAMMABLE POLYPHONIC SYNTHESIZER", font(sc(13), "SemiBold"), GREY, sc(2))
    draw_text(d, sc(40), sc(522), "6 VOICES  \u00b7  DCO  \u00b7  VCF  \u00b7  VCA  \u00b7  CHORUS",
              font(sc(13), "Regular"), GREY_DIM, sc(2))
    # LCD and page LEDs.
    lw, lh = lcd(d, 432, 366, LCD_LINE1, page["lcd"])
    leds(d, glow, page["led"])
    # Data dial.
    data_dial(d, 1080, 470, 86)
    # Credit line along the bottom of the band, on every page.
    line(d, [(40, 596), (W - 40, 596)], LINE_DIM, 1)
    draw_text(d, sc(W / 2), sc(606), CREDIT, font(sc(13), "SemiBold"), GREY, sc(1.2), "center")


def render_page(page):
    base = pinstripe_base()
    art = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    glow_layer = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(art)
    g = ImageDraw.Draw(glow_layer)
    f_title = font(sc(16), "SemiBold")
    for r, title in enumerate(page["rows"]):
        section_frame(d, r, title, f_title)
    if page.get("plate"):
        plate(d, *page["plate"])
    if page.get("diagram") == "bend":
        diagram_bend(d)
    elif page.get("diagram") == "adsr":
        diagram_adsr(d)
    band(d, g, page)
    glow_layer = glow_layer.filter(ImageFilter.GaussianBlur(sc(7)))
    combined = Image.alpha_composite(glow_layer, art)
    combined = combined.resize((W, H), Image.LANCZOS)
    out = base.convert("RGBA")
    out.alpha_composite(combined)
    return out.convert("RGB")


# --- film strips -------------------------------------------------------------------------------
KS = 4  # supersampling for the controls


def knob_frame(v, bipolar):
    size = 90
    n = size * KS
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    c = n / 2

    def circ(r, **kw):
        d.ellipse([c - r * KS, c - r * KS, c + r * KS, c + r * KS], **kw)

    def arc(r, a0, a1, colour, width):
        # Angles in degrees clockwise from 12 o'clock.
        if a1 < a0:
            a0, a1 = a1, a0
        if a1 - a0 < 0.2:
            return
        d.arc([c - r * KS, c - r * KS, c + r * KS, c + r * KS], a0 - 90, a1 - 90, fill=colour, width=int(width * KS))

    arc(40.5, -135, 135, (44, 44, 44, 255), 3.5)
    angle = -135 + 270 * v
    if bipolar:
        arc(40.5, 0, angle, ACCENT + (255,), 3.5)
        tx = c
        d.line([(tx, c - 45 * KS), (tx, c - 43 * KS)], fill=(200, 200, 200, 255), width=2 * KS)
    else:
        arc(40.5, -135, angle, ACCENT + (255,), 3.5)
    # Skirt with knurling that turns with the knob.
    circ(33, fill=(10, 10, 10, 255))
    for i in range(40):
        a = math.radians(angle + 360 * i / 40 - 90)
        d.line([(c + 28.5 * KS * math.cos(a), c + 28.5 * KS * math.sin(a)),
                (c + 32.5 * KS * math.cos(a), c + 32.5 * KS * math.sin(a))], fill=(46, 46, 46, 255), width=KS)
    # Cap: soft radial shading, lit from above.
    for i in range(27 * KS, 0, -1):
        t = i / (27 * KS)
        v_ = int(18 + 18 * t)
        d.ellipse([c - i, c - i - 0.6 * KS * (1 - t), c + i, c + i - 0.6 * KS * (1 - t)], fill=(v_, v_, v_, 255))
    circ(27, outline=(62, 62, 62, 255), width=KS)
    # Pointer.
    a = math.radians(angle - 90)
    d.line([(c + 9 * KS * math.cos(a), c + 9 * KS * math.sin(a)),
            (c + 25 * KS * math.cos(a), c + 25 * KS * math.sin(a))], fill=(244, 244, 244, 255), width=3 * KS)
    return img.resize((size, size), Image.LANCZOS)


def fader_frame(v):
    w, h = 248, 36
    img = Image.new("RGBA", (w * KS, h * KS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    def R(x0, y0, x1, y1, **kw):
        d.rectangle([x0 * KS, y0 * KS, x1 * KS, y1 * KS], **kw)

    lo, hi = 24, 224                      # travel of the cap centre
    cx = lo + (hi - lo) * v
    for i in range(11):                   # scale ticks above and below the slot
        x = lo + (hi - lo) * i / 10
        long_tick = i in (0, 5, 10)
        col = (120, 120, 120, 255) if long_tick else (74, 74, 74, 255)
        R(x - 0.5, 1, x + 0.5, 5 if long_tick else 4, fill=col)
        R(x - 0.5, 31 if long_tick else 32, x + 0.5, 35, fill=col)
    d.rounded_rectangle([12 * KS, 14 * KS, 236 * KS, 22 * KS], radius=3 * KS, fill=(4, 4, 4, 255),
                        outline=(52, 52, 52, 255), width=KS)
    if cx - 16 > 0:
        R(16, 17, cx, 19, fill=ACCENT + (255,))
    # Slider cap.
    d.rounded_rectangle([(cx - 11) * KS, 3 * KS, (cx + 11) * KS, 33 * KS], radius=3 * KS, fill=(16, 16, 16, 255),
                        outline=(70, 70, 70, 255), width=KS)
    R(cx - 10, 4, cx + 10, 11, fill=(40, 40, 40, 255))
    for gy in (9, 13, 23, 27):
        R(cx - 8, gy, cx + 8, gy + 0.6, fill=(4, 4, 4, 255))
    R(cx - 1, 6, cx + 1, 30, fill=(240, 240, 240, 255))
    return img.resize((w, h), Image.LANCZOS)


def strip(frames_fn, n=127):
    frames = [frames_fn(i / (n - 1)) for i in range(n)]
    w, h = frames[0].size
    out = Image.new("RGBA", (w, h * n), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        out.paste(f, (0, i * h))
    return out


# --- preview -----------------------------------------------------------------------------------
def preview_page(bg, page_spec, params, strips):
    img = bg.convert("RGBA")
    d = ImageDraw.Draw(img)
    by_name = {p["name"].lower(): p for p in params}
    f_name, f_val = ui_font(23), ui_font(27, bold=True)
    f_fname, f_fval = ui_font(21), ui_font(24, bold=True)
    for i, ctl in enumerate(page_spec["controls"]):
        if not isinstance(ctl, dict):
            continue
        p = by_name[ctl["param"].lower()]
        row, col = divmod(i, 4)
        x, y = SLOT_X[col], SLOT_Y[row]
        frame = int(round(p["default"] * 126))
        value = (p["display"] + " " + p["label"]).strip()
        if ctl["widget"] == "knob":
            key = "knob_bi" if ctl.get("polarity") == "bipolar" else "knob_uni"
            s = strips[key]
            img.alpha_composite(s.crop((0, frame * 90, 90, frame * 90 + 90)), (x + 8, y + 8))
            d.text((x + 110, y + 14), p["name"], font=f_name, fill=(168, 168, 168))
            d.text((x + 110, y + 50), value, font=f_val, fill=(255, 255, 255))
        elif ctl["widget"] == "fader":
            s = strips["fader_h_uni"]
            img.alpha_composite(s.crop((0, frame * 36, 248, frame * 36 + 36)), (x + 15, y + 54))
            d.text((x + 15, y + 10), p["name"], font=f_fname, fill=(168, 168, 168))
            d.text((x + 263, y + 10), value, font=f_fval, fill=(255, 255, 255), anchor="ra")
    # The MPC's Q-Link rectangle around the first group, as when a knob in it is touched.
    used = [i for i, c in enumerate(page_spec["controls"]) if isinstance(c, dict) and i < 4]
    if used:
        x0, x1 = SLOT_X[min(used)] - 10, SLOT_X[max(used)] + SLOT_W + 10
        d.rectangle([x0, SLOT_Y[0] - 10, x1, SLOT_Y[0] + SLOT_H + 10], outline=ACCENT + (255,), width=1)
    return img.convert("RGB")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--assets", default=os.path.join(PROJECT, "assets"))
    ap.add_argument("--pages", action="store_true", help="also write full-size page previews to build/skin-preview/")
    args = ap.parse_args()
    os.makedirs(args.assets, exist_ok=True)

    ui = json.load(open(os.path.join(PROJECT, "ui.json"), encoding="utf-8"))
    if [p["name"] for p in ui["pages"]] != [p["name"] for p in PAGES]:
        sys.exit("make_skin: ui.json pages %s do not match PAGES in this script" % [p["name"] for p in ui["pages"]])

    strips = {
        "knob_uni": strip(lambda v: knob_frame(v, False)),
        "knob_bi": strip(lambda v: knob_frame(v, True)),
        "fader_h_uni": strip(fader_frame),
    }
    for name, img in strips.items():
        img.save(os.path.join(args.assets, name + ".png"), optimize=True)
    backgrounds = {}
    for page in PAGES:
        bg = render_page(page)
        backgrounds[page["key"]] = bg
        bg.save(os.path.join(args.assets, "bg_%s.png" % page["key"]), optimize=True)
    print("make_skin: wrote %d files to %s" % (len(strips) + len(PAGES), args.assets))

    params_path = os.path.join(PROJECT, "build", "params.json")
    if not os.path.isfile(params_path):
        print("make_skin: no build/params.json yet; build the plugin once to get a preview")
        return
    params = json.load(open(params_path, encoding="utf-8"))["params"]
    shots = [preview_page(backgrounds[p["key"]], spec, params, strips) for p, spec in zip(PAGES, ui["pages"])]
    if args.pages:
        out_dir = os.path.join(PROJECT, "build", "skin-preview")
        os.makedirs(out_dir, exist_ok=True)
        for p, shot in zip(PAGES, shots):
            shot.save(os.path.join(out_dir, "%s.png" % p["key"]))
    # Contact sheet: all pages at half size, two columns.
    tw, th = W // 2, H // 2
    sheet = Image.new("RGB", (tw * 2 + 30, (th + 40) * 3 + 10), (40, 40, 40))
    sd = ImageDraw.Draw(sheet)
    for i, (p, shot) in enumerate(zip(PAGES, shots)):
        x, y = 10 + (i % 2) * (tw + 10), 10 + (i // 2) * (th + 40)
        sd.text((x, y), p["name"], font=ui_font(20, bold=True), fill=(230, 230, 230))
        sheet.paste(shot.resize((tw, th), Image.LANCZOS), (x, y + 28))
    sheet.save(os.path.join(HERE, "preview.png"), optimize=True)
    print("make_skin: wrote preview %s" % os.path.join(HERE, "preview.png"))


if __name__ == "__main__":
    main()
