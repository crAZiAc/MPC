#!/usr/bin/env python3
"""make_skin.py - draws 303's silver bass-box panel skin (an homage to the early-80s bass line look).

Writes into plugins/303/assets/ (build.py copies assets/ into "Plugin Skins/"):
  bg_voice.png, bg_seq.png, bg_steps1..4.png   1280 x 628 page backgrounds (silver brushed panel)
  knob_uni.png, knob_bi.png                    90 x 90 film strips, 127 frames (black knob, white pointer)
  seg2/3/4_on.png, seg2/3/4_off.png            segment switch overlays: red LED (lit when selected), pressed shading.
                                               The keys and their captions are painted into the backgrounds, because
                                               the MPC does not show gen_ui.py's caption labels over the buttons.
  toggle_on.png, toggle_off.png                64 x 32 step key with a red LED (Accent / Slide)

The images keep the UI kit's file names, sizes and frame counts, so tools/gen_ui.py lays the pages out exactly
as before; only the pictures change. The backgrounds are drawn around gen_ui.py's 4 x 4 slot grid (SLOT_X /
SLOT_Y below must match tools/gen_ui.py) and must match the page order and rows in ui.json.

  python plugins/303/skin/make_skin.py            # assets + skin/preview.png
  python plugins/303/skin/make_skin.py --pages    # also full-size per-page previews in build/skin-preview/

Needs build/params.json (run a build first): it gives the switch captions and the preview's default values;
it approximates the MPC's own label fonts, so text there is close but not exact.

Needs Pillow. Uses Bahnschrift (Windows) when present, else Arial Bold / DejaVu Sans; the committed PNGs are
what ships, so regenerating on another machine may change the lettering slightly.
SPDX-License-Identifier: MIT
"""

import argparse
import json
import math
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)

# --- geometry from tools/gen_ui.py -------------------------------------------------------------
SLOT_X = [23, 343, 663, 983]
SLOT_Y = [45, 196, 346, 497]
SLOT_W, SLOT_H = 278, 107
W, H = 1280, 628
FRAME_PAD = 13
GAP_X = [322, 642, 962]
SEGMENTS = {2: (122, [15, 141]), 3: (80, [15, 99, 183]), 4: (58, [15, 77, 139, 201])}
TOGGLE_POS = (186 + 10, 20 + 18)     # 64 x 32 image centred in the toggle's 84 x 68 button

S = 2                                # supersampling for the page art

# --- palette -----------------------------------------------------------------------------------
PANEL_TOP, PANEL_BOT = (214, 216, 218), (180, 182, 185)
INK = (20, 20, 20)
INK_DIM = (96, 97, 100)
SILVER_TEXT = (226, 227, 229)
BAND = (22, 22, 22)
RED = (214, 48, 30)
LED_ON = (255, 50, 26)
LED_OFF = (92, 30, 24)
KEY_LIGHT = (226, 226, 222)
KEY_DARK = (46, 46, 48)

# --- pages: must follow ui.json (order, rows, empty slots) --------------------------------------
PAGES = [
    {"key": "voice", "name": "VOICE",
     "rows": ["VCF  \u00b7  FILTER ENVELOPE", "VCO  \u00b7  ACCENT  \u00b7  VOLUME", "DRIVE  \u00b7  SLIDE  \u00b7  MIDI"],
     "plate": (2, 3), "band": 476},
    {"key": "seq", "name": "SEQ", "rows": ["SEQUENCER"], "band": 330, "seqband": True},
    {"key": "write", "name": "WRITE",
     "rows": ["STEP RECORD", "PATTERN GENERATOR", "GENERATOR  ·  SHIFT PATTERN"], "band": 476, "writeband": True},
] + [
    {"key": "steps%d" % (p + 1), "name": "%d-%d" % (4 * p + 1, 4 * p + 4),
     "rows": ["STEP %d" % (4 * p + r + 1) for r in range(4)], "downbeat": True}
    for p in range(4)
]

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


# --- helpers -----------------------------------------------------------------------------------
def sc(v):
    return int(round(v * S))


def rect(d, x0, y0, x1, y1, **kw):
    d.rectangle([sc(x0), sc(y0), sc(x1), sc(y1)], **kw)


def rrect(d, x0, y0, x1, y1, r, **kw):
    d.rounded_rectangle([sc(x0), sc(y0), sc(x1), sc(y1)], radius=sc(r), **kw)


def line(d, pts, fill, width=1):
    d.line([(sc(x), sc(y)) for x, y in pts], fill=fill, width=max(1, sc(width)), joint="curve")


def brushed_panel():
    """Silver panel: a soft vertical gradient with fine horizontal brushing (deterministic)."""
    rng = random.Random(303)
    nw = W // 24
    noise = Image.new("L", (nw, H))
    noise.putdata([int(128 + rng.gauss(0, 34)) for _ in range(nw * H)])
    noise = noise.resize((W, H), Image.BILINEAR)
    img = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(img)
    for y in range(H):
        t = y / (H - 1)
        d.line([(0, y), (W, y)], fill=tuple(int(PANEL_TOP[k] + (PANEL_BOT[k] - PANEL_TOP[k]) * t) for k in range(3)))
    px, npx = img.load(), noise.load()
    for y in range(H):
        for x in range(W):
            o = (npx[x, y] - 128) * 0.09
            r, g, b = px[x, y]
            px[x, y] = (int(r + o), int(g + o), int(b + o))
    return img


# --- page parts --------------------------------------------------------------------------------
def section_frame(d, row, title, f_title, chip=INK):
    x0, x1 = SLOT_X[0] - FRAME_PAD, SLOT_X[3] + SLOT_W + FRAME_PAD
    y0, y1 = SLOT_Y[row] - FRAME_PAD, SLOT_Y[row] + SLOT_H + FRAME_PAD
    rrect(d, x0, y0, x1, y1, 5, outline=INK, width=sc(2))
    for gx in GAP_X:
        line(d, [(gx, y0 + 16), (gx, y1 - 16)], INK_DIM, 1)
    # Title on a black (or red) printed chip that breaks the top line.
    tw = text_w(title, f_title, sc(2.5)) / S
    tx = x0 + 20
    rrect(d, tx - 10, y0 - 10, tx + tw + 10, y0 + 10, 3, fill=chip)
    draw_text(d, sc(tx), sc(y0 - 6), title, f_title, SILVER_TEXT, spacing=sc(2.5))


def plate(d, row, col):
    """Fills the empty slot on VOICE with a printed note about MIDI mode."""
    x0, y0 = SLOT_X[col] + 14, SLOT_Y[row] + 12
    x1, y1 = SLOT_X[col] + SLOT_W - 14, SLOT_Y[row] + SLOT_H - 12
    rrect(d, x0, y0, x1, y1, 4, outline=INK_DIM, width=sc(1))
    cx = (x0 + x1) / 2
    draw_text(d, sc(cx), sc(y0 + 14), "MIDI MODE", font(sc(14), "Bold"), INK, sc(3), "center")
    draw_text(d, sc(cx), sc(y0 + 38), "OVERLAPPING NOTES SLIDE", font(sc(13), "SemiBold"), INK_DIM, sc(1.2), "center")
    draw_text(d, sc(cx), sc(y0 + 58), "VELOCITY >= ACC VEL: ACCENT", font(sc(13), "SemiBold"), INK_DIM, sc(1.2), "center")


def keyboard(d, x, y, key_w=44, key_h=30, pitch=56):
    """The one-octave button keyboard of a bass box: naturals below, sharps above, C to C."""
    f = font(sc(12), "Bold")
    naturals = "CDEFGABC"
    for i, n in enumerate(naturals):
        kx = x + i * pitch
        rrect(d, kx, y + key_h + 12, kx + key_w, y + 2 * key_h + 12, 3, fill=KEY_LIGHT, outline=(0, 0, 0), width=sc(1))
        draw_text(d, sc(kx + key_w / 2), sc(y + key_h + 12 + 10), n, f, INK, 0, "center")
    for i, n in ((0, "C#"), (1, "D#"), (3, "F#"), (4, "G#"), (5, "A#")):
        kx = x + i * pitch + pitch / 2
        rrect(d, kx, y, kx + key_w, y + key_h, 3, fill=KEY_DARK, outline=(0, 0, 0), width=sc(1))
        draw_text(d, sc(kx + key_w / 2), sc(y + 10), n, f, SILVER_TEXT, sc(0.5), "center")
    return 7 * pitch + key_w


def name_plate(d, x, y, big):
    f_big = font(sc(118 if big else 92), "Bold")
    w = draw_text(d, sc(x), sc(y), "303", f_big, SILVER_TEXT, sc(4)) / S
    draw_text(d, sc(x + w + 22), sc(y + (14 if big else 8)), "crAZiAc", font(sc(28), "SemiBold"), RED, sc(2))
    draw_text(d, sc(x + w + 22), sc(y + (56 if big else 46)), "ACID BASS LINE", font(sc(20), "SemiBold"), SILVER_TEXT, sc(3))
    draw_text(d, sc(x + w + 22), sc(y + (84 if big else 72)), "COMPUTER CONTROLLED", font(sc(13), "Regular"),
              (150, 150, 152), sc(3))
    return w


def step_lane(d, x, y, cell=34, pitch=37):
    """Steps 1..16 as printed boxes with the page each group lives on."""
    f = font(sc(13), "Bold")
    for i in range(16):
        cx = x + i * pitch + (i // 4) * 8
        down = (i % 4 == 0)
        rrect(d, cx, y, cx + cell, y + cell, 3, fill=RED if down else (52, 52, 54), outline=(0, 0, 0), width=sc(1))
        draw_text(d, sc(cx + cell / 2), sc(y + 11), str(i + 1), f, SILVER_TEXT, 0, "center")
    for g in range(4):
        gx0 = x + g * (4 * pitch + 8)
        gx1 = gx0 + 3 * pitch + cell
        line(d, [(gx0 + 2, y + cell + 10), (gx0 + 2, y + cell + 16), (gx1 - 2, y + cell + 16), (gx1 - 2, y + cell + 10)],
             (130, 130, 132), 1.5)
        draw_text(d, sc((gx0 + gx1) / 2), sc(y + cell + 24), "PAGE %d-%d" % (4 * g + 1, 4 * g + 4),
                  font(sc(12), "SemiBold"), (150, 150, 152), sc(2), "center")


def band(d, page):
    y0 = page["band"]
    rect(d, 0, y0, W, H, fill=BAND)
    line(d, [(0, y0), (W, y0)], (0, 0, 0), 2)
    line(d, [(0, y0 + 4), (W, y0 + 4)], RED, 2)
    if page.get("seqband"):
        name_plate(d, 40, 372, big=True)
        draw_text(d, sc(40), sc(520), "PATTERN MODE", font(sc(15), "Bold"), RED, sc(3))
        draw_text(d, sc(40), sc(546), "TRANSPORT PLAYING: LOCKED TO THE SONG, STEP 1 ON THE BAR",
                  font(sc(13), "SemiBold"), (170, 170, 172), sc(1.5))
        draw_text(d, sc(40), sc(568), "STOPPED: HOLD A PAD TO RUN THE PATTERN",
                  font(sc(13), "SemiBold"), (170, 170, 172), sc(1.5))
        draw_text(d, sc(40), sc(590), "LAST KEY TRANSPOSES  \u00b7  C3 PLAYS IT AS WRITTEN",
                  font(sc(13), "SemiBold"), (170, 170, 172), sc(1.5))
        keyboard(d, 820, 372)
        step_lane(d, 640, 500)
        draw_text(d, sc(640), sc(590), "EACH STEP:  NOTE  \u00b7  NOTE / TIE / REST  \u00b7  ACCENT  \u00b7  SLIDE",
                  font(sc(13), "SemiBold"), (170, 170, 172), sc(1.5))
    elif page.get("writeband"):
        name_plate(d, 40, y0 + 34, big=False)
        f_h, f_t = font(sc(14), "Bold"), font(sc(13), "SemiBold")
        grey = (170, 170, 172)
        draw_text(d, sc(640), sc(y0 + 30), "STEP REC", f_h, RED, sc(3))
        draw_text(d, sc(640), sc(y0 + 54), "EACH NOTE YOU PLAY FILLS THE NEXT STEP", f_t, grey, sc(1.5))
        draw_text(d, sc(640), sc(y0 + 76), "HIT HARD = ACCENT  ·  HOLD + PLAY NEXT = SLIDE", f_t, grey, sc(1.5))
        draw_text(d, sc(640), sc(y0 + 98), "REST / TIE BUTTONS WRITE A REST / TIE", f_t, grey, sc(1.5))
        draw_text(d, sc(640), sc(y0 + 120), "GENERATE: A NEW RANDOM LINE EVERY PRESS", f_t, grey, sc(1.5))
    else:
        name_plate(d, 40, y0 + 34, big=False)
        keyboard(d, 820, y0 + 36)


def switch_keys(d, page_spec, params):
    """Paints every segment switch's keys and their captions into the page art.

    The MPC does not show the caption labels gen_ui.py puts over segment buttons, so the captions live in the
    background instead; the seg*_on / seg*_off images only add the LED and the pressed shading on top.
    """
    by_name = {p["name"].lower(): p for p in params}
    f_cap = font(sc(19), "SemiBold")
    for i, ctl in enumerate(page_spec["controls"]):
        if not isinstance(ctl, dict) or ctl.get("widget") != "switch":
            continue
        p = by_name[ctl["param"].lower()]
        if p.get("kind") == "bool" or len(p.get("choices") or []) < 2:
            continue                                   # toggles carry no caption
        width, xs = SEGMENTS[len(p["choices"])]
        row, col = divmod(i, 4)
        for choice, sx in zip(p["choices"], xs):
            x0, y0 = SLOT_X[col] + sx, SLOT_Y[row] + 54
            rrect(d, x0, y0, x0 + width - 0.5, y0 + 39.5, 4, fill=(30, 30, 30))
            rrect(d, x0 + 1, y0 + 1, x0 + width - 1.5, y0 + 37.5, 3, fill=KEY_LIGHT)
            line(d, [(x0 + 4, y0 + 2), (x0 + width - 5, y0 + 2)], (250, 250, 248), 1)
            draw_text(d, sc(x0 + width / 2), sc(y0 + 16), choice, f_cap, INK, sc(0.5), "center")


def render_page(page, page_spec=None, params=None):
    base = brushed_panel()
    art = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(art)
    if page_spec is not None:
        switch_keys(d, page_spec, params)
    f_title = font(sc(15), "Bold")
    for r, title in enumerate(page["rows"]):
        chip = INK
        if page.get("downbeat"):
            step = int(title.split()[-1])
            chip = RED if step % 4 == 1 else INK
        section_frame(d, r, title, f_title, chip)
    if page.get("plate"):
        plate(d, *page["plate"])
    if page.get("band"):
        band(d, page)
    combined = art.resize((W, H), Image.LANCZOS)
    out = base.convert("RGBA")
    out.alpha_composite(combined)
    return out.convert("RGB")


# --- film strips and buttons -------------------------------------------------------------------
KS = 4  # supersampling for the controls


def knob_frame(v, bipolar):
    """A black bass-box knob with a white pointer line, over a printed scale with a red value arc."""
    size = 90
    n = size * KS
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    c = n / 2

    def circ(r, **kw):
        d.ellipse([c - r * KS, c - r * KS, c + r * KS, c + r * KS], **kw)

    def arc(r, a0, a1, colour, width):
        if a1 < a0:
            a0, a1 = a1, a0
        if a1 - a0 < 0.2:
            return
        d.arc([c - r * KS, c - r * KS, c + r * KS, c + r * KS], a0 - 90, a1 - 90, fill=colour, width=int(width * KS))

    # Printed scale: dark track with 11 ticks.
    arc(41, -135, 135, (60, 60, 62, 255), 2.5)
    for i in range(11):
        a = math.radians(-135 + 27 * i - 90)
        d.line([(c + 38 * KS * math.cos(a), c + 38 * KS * math.sin(a)),
                (c + 44 * KS * math.cos(a), c + 44 * KS * math.sin(a))], fill=(30, 30, 30, 255), width=int(1.5 * KS))
    angle = -135 + 270 * v
    if bipolar:
        arc(41, 0, angle, RED + (255,), 3.5)
    else:
        arc(41, -135, angle, RED + (255,), 3.5)
    # Drop shadow, then the knob: flat skirt and a slightly domed top.
    sh = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    ImageDraw.Draw(sh).ellipse([c - 33 * KS, c - 31 * KS, c + 33 * KS, c + 35 * KS], fill=(0, 0, 0, 120))
    img.alpha_composite(sh.filter(ImageFilter.GaussianBlur(3 * KS)))
    circ(33, fill=(16, 16, 17, 255))
    circ(33, outline=(4, 4, 4, 255), width=KS)
    for i in range(26 * KS, 0, -1):
        t = i / (26 * KS)
        g = int(26 + 26 * (1 - t) ** 1.5)
        d.ellipse([c - i, c - i - 1.2 * KS * (1 - t), c + i, c + i - 1.2 * KS * (1 - t)], fill=(g, g, g + 1, 255))
    circ(26, outline=(70, 70, 72, 255), width=KS)
    # Pointer line, skirt to near the centre.
    a = math.radians(angle - 90)
    d.line([(c + 8 * KS * math.cos(a), c + 8 * KS * math.sin(a)),
            (c + 32 * KS * math.cos(a), c + 32 * KS * math.sin(a))], fill=(246, 246, 246, 255), width=3 * KS)
    return img.resize((size, size), Image.LANCZOS)


def key_image(w, h, on, led="top"):
    """A light-grey push key with a red LED (lit when on)."""
    img = Image.new("RGBA", (w * KS, h * KS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    face = (206, 206, 202) if on else KEY_LIGHT
    d.rounded_rectangle([0, 0, w * KS - 1, h * KS - 1], radius=4 * KS, fill=(30, 30, 30, 255))
    d.rounded_rectangle([1 * KS, 1 * KS, w * KS - 1 - 1 * KS, h * KS - 1 - 2 * KS], radius=3 * KS, fill=face + (255,))
    if not on:   # a highlight along the top edge of a key that is up
        d.line([(4 * KS, 2 * KS), (w * KS - 4 * KS, 2 * KS)], fill=(250, 250, 248, 255), width=KS)
    col = LED_ON if on else LED_OFF
    if led == "top":
        lw = min(26, w - 16)
        x0 = (w - lw) / 2
        d.rounded_rectangle([x0 * KS, 4 * KS, (x0 + lw) * KS, 8 * KS], radius=2 * KS, fill=col + (255,))
    else:        # centred round LED
        r = 5
        cx, cy = w / 2, (h - 1) / 2
        if on:
            glow = Image.new("RGBA", img.size, (0, 0, 0, 0))
            ImageDraw.Draw(glow).ellipse([(cx - 11) * KS, (cy - 11) * KS, (cx + 11) * KS, (cy + 11) * KS],
                                         fill=(255, 60, 30, 150))
            img.alpha_composite(glow.filter(ImageFilter.GaussianBlur(3 * KS)))
            d = ImageDraw.Draw(img)
        d.ellipse([(cx - r) * KS, (cy - r) * KS, (cx + r) * KS, (cy + r) * KS], fill=col + (255,),
                  outline=(20, 20, 20, 255), width=KS)
        if on:
            d.ellipse([(cx - 2) * KS, (cy - 3) * KS, (cx + 1) * KS, (cy - 1) * KS], fill=(255, 190, 160, 255))
    return img.resize((w, h), Image.LANCZOS)


def seg_overlay(w, h, on):
    """Drawn over a key painted in the background: the LED, plus a pressed (darker) face when selected."""
    img = Image.new("RGBA", (w * KS, h * KS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    if on:
        d.rounded_rectangle([1 * KS, 1 * KS, w * KS - 1 - 1 * KS, h * KS - 1 - 2 * KS], radius=3 * KS,
                            fill=(0, 0, 0, 34))
    lw = min(26, w - 16)
    x0 = (w - lw) / 2
    d.rounded_rectangle([x0 * KS, 4 * KS, (x0 + lw) * KS, 8 * KS], radius=2 * KS,
                        fill=(LED_ON if on else LED_OFF) + (255,))
    return img.resize((w, h), Image.LANCZOS)


def strip(frames_fn, n=127):
    frames = [frames_fn(i / (n - 1)) for i in range(n)]
    w, h = frames[0].size
    out = Image.new("RGBA", (w, h * n), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        out.paste(f, (0, i * h))
    return out


# --- preview -----------------------------------------------------------------------------------
TEXT, MUTED = (17, 17, 17), (58, 58, 58)     # ui.json style text / muted


def preview_page(bg, page_spec, params, images):
    img = bg.convert("RGBA")
    d = ImageDraw.Draw(img)
    by_name = {p["name"].lower(): p for p in params}
    f_name, f_val = ui_font(23), ui_font(27, bold=True)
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
            s = images[key]
            img.alpha_composite(s.crop((0, frame * 90, 90, frame * 90 + 90)), (x + 8, y + 8))
            d.text((x + 110, y + 14), p["name"], font=f_name, fill=MUTED)
            d.text((x + 110, y + 50), value, font=f_val, fill=TEXT)
        elif ctl["widget"] == "switch":
            choices = p.get("choices") or ["Off", "On"]
            if p.get("kind") == "bool" or len(choices) == 1:
                on = p["default"] >= 0.5
                img.alpha_composite(images["toggle_on" if on else "toggle_off"], (x + TOGGLE_POS[0], y + TOGGLE_POS[1]))
                d.text((x + 15, y + 12), p["name"], font=f_name, fill=MUTED)
                d.text((x + 15, y + 52), value, font=f_val, fill=TEXT)
            else:
                n = len(choices)
                width, xs = SEGMENTS[n]
                sel = int(round(p["default"] * (n - 1)))
                d.text((x + 15, y + 8), p["name"], font=ui_font(21), fill=MUTED)
                for ci, (choice, sx) in enumerate(zip(choices, xs)):
                    img.alpha_composite(images["seg%d_%s" % (n, "on" if ci == sel else "off")], (x + sx, y + 54))
    used = [i for i, c in enumerate(page_spec["controls"]) if isinstance(c, dict) and i < 4]
    if used:
        x0, x1 = SLOT_X[min(used)] - 10, SLOT_X[max(used)] + SLOT_W + 10
        d.rectangle([x0, SLOT_Y[0] - 10, x1, SLOT_Y[0] + SLOT_H + 10], outline=RED + (255,), width=1)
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

    images = {
        "knob_uni": strip(lambda v: knob_frame(v, False)),
        "knob_bi": strip(lambda v: knob_frame(v, True)),
        "toggle_on": key_image(64, 32, True, led="centre"),
        "toggle_off": key_image(64, 32, False, led="centre"),
    }
    for n, (width, _xs) in SEGMENTS.items():
        images["seg%d_on" % n] = seg_overlay(width, 40, True)
        images["seg%d_off" % n] = seg_overlay(width, 40, False)
    for name, img in images.items():
        img.save(os.path.join(args.assets, name + ".png"), optimize=True)
    params_path = os.path.join(PROJECT, "build", "params.json")
    if not os.path.isfile(params_path):
        sys.exit("make_skin: no build/params.json yet; build the plugin once first (the switch captions need it)")
    params = json.load(open(params_path, encoding="utf-8"))["params"]
    backgrounds = {}
    for page, spec in zip(PAGES, ui["pages"]):
        bg = render_page(page, spec, params)
        backgrounds[page["key"]] = bg
        bg.save(os.path.join(args.assets, "bg_%s.png" % page["key"]), optimize=True)
    print("make_skin: wrote %d files to %s" % (len(images) + len(PAGES), args.assets))

    shots = [preview_page(backgrounds[p["key"]], spec, params, images) for p, spec in zip(PAGES, ui["pages"])]
    if args.pages:
        out_dir = os.path.join(PROJECT, "build", "skin-preview")
        os.makedirs(out_dir, exist_ok=True)
        for p, shot in zip(PAGES, shots):
            shot.save(os.path.join(out_dir, "%s.png" % p["key"]))
    # Contact sheet: all pages at half size, two columns.
    tw, th = W // 2, H // 2
    rows = (len(PAGES) + 1) // 2
    sheet = Image.new("RGB", (tw * 2 + 30, (th + 40) * rows + 10), (40, 40, 40))
    sd = ImageDraw.Draw(sheet)
    for i, (p, shot) in enumerate(zip(PAGES, shots)):
        x, y = 10 + (i % 2) * (tw + 10), 10 + (i // 2) * (th + 40)
        sd.text((x, y), p["name"], font=ui_font(20, bold=True), fill=(230, 230, 230))
        sheet.paste(shot.resize((tw, th), Image.LANCZOS), (x, y + 28))
    sheet.save(os.path.join(HERE, "preview.png"), optimize=True)
    print("make_skin: wrote preview %s" % os.path.join(HERE, "preview.png"))


if __name__ == "__main__":
    main()
