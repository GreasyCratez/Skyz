"""Skyz's pages as stomp3d scenes: the sky-blue anodised pedal and our pale deck (PEDAL), and our second box (MORE), on the
butcher-block desk, in the flat page's own positions. make_skin.py --scene exports a page, tools/stomp3d/bake.py bakes it
into tools/chassis/ (tools/chassis_more/).
MIT, (c) 2026 GreasyCratez.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "stomp3d"))
import stomp3d  # noqa: E402
import gc_mark  # noqa: E402
import skin  # noqa: E402
import wordmark  # noqa: E402

SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
K = stomp3d.K

PEDAL = (24, 16, 524, 594)
DECK = (572, 16, 684, 594)
MID = PEDAL[0] + PEDAL[2] // 2       # 286
FACE_D = 92
KNOBS = {"Decay": (108, 124), "Mix": (464, 124), "Pre-Delay": (108, 284), "Shimmer": (464, 284), "Low": (226, 252), "High": (346, 252)}
LEVERS = {"Verb": (244, 118), "Mod": (328, 118)}
FOOT = {"Fav": (108, 536), "Engage": (464, 536)}
LED_Y, FOOT_D = 448, 70
WORD_Y, WORD_W = 412, 212

COLS = (662, 827, 992, 1157)
ROWS = (76, 192, 308, 424)
DECK_KNOB, NAME_DY, WIN_DY, WIN_W, WIN_H = 54, 40, 64, 104, 25
SKY = (598, 514, 632, 72)            # the window: x, y, w, h

MORE = (40, 16, 1200, 594)
MX = 190
MROWS = (98, 226, 354, 482)
MWIN_DY = 74
MSKY = (420, 128, 760, 286)

WHITE = (250, 252, 253)
NAVY = (10, 30, 44)
BLUE = (0, 138, 181)
PALE = (166, 190, 202)
GLASS = (10, 24, 36)
CAM = dict(zoom=.988)

ANODE = dict(color=BLUE, finish="flake", flake_color=(70, 190, 222), bevel=.11,
             finish_opts=dict(metal=.62, rough=.36, coat=.22, spec=.45, flake_scale=150, flake_amount=.30))
PALE_BOX = dict(color=PALE, finish="satin", bevel=.09, finish_opts=dict(metal=.35, rough=.44, coat=.12, spec=.35))


def styles():
    knob = dict(shape="capped", skirt=(12, 12, 14), rough=.30, coat=.5, cap_color=(212, 214, 214), cap_metal=1.0, cap=.62, spin=.85, flutes=8)
    return {"face": dict(knob, height=.30), "deck": dict(knob, height=.19)}


def drift(pr, x, y, w, h):
    """The softest drift of cloud in the anodising, tone on tone, in the empty lower half of the face only."""
    with pr.layer(opacity=.055, blur=13) as d:
        for cx, cy, rx, ry in ((.20, .60, .20, .020), (.42, .625, .26, .024), (.74, .595, .22, .018), (.62, .86, .24, .020), (.34, .885, .20, .016)):
            d.ellipse([x + w * (cx - rx), y + h * (cy - ry), x + w * (cx + rx), y + h * (cy + ry)], fill=WHITE + (255,))


def shade(pr, x, y, w, h):
    """The rolled front and back edges: the blue goes deep there."""
    with pr.layer(opacity=.42, blur=9) as d:
        d.rectangle([x - 4, y - 12, x + w + 4, y + 9], fill=(0, 34, 52, 255))
        d.rectangle([x - 4, y + h - 13, x + w + 4, y + h + 12], fill=(0, 34, 52, 255))


def build(widgets):
    x0, y0, w, h = PEDAL
    dx0, dy0, dw, dh = DECK
    sc = stomp3d.Scene(slabs=[dict(id="pedal", rect=list(PEDAL), height=.62, radius=20, **ANODE),
                              dict(id="deck", rect=list(DECK), height=.40, radius=20, **PALE_BOX)], styles=styles(), camera=CAM)
    pr = sc.print
    d = pr.d
    shade(pr, x0, y0, w, h)
    drift(pr, x0, y0, w, h)
    for p, (cx, cy) in KNOBS.items():
        for k in range(11):                                      # small ticks, 7 o'clock to 5 o'clock
            a = math.radians(-150 + 30 * k)
            r0, r1 = FACE_D / 2 + 5, FACE_D / 2 + (12 if k in (0, 5, 10) else 9)
            d.line([(cx + r0 * math.sin(a), cy - r0 * math.cos(a)), (cx + r1 * math.sin(a), cy - r1 * math.cos(a))], fill=WHITE + (255,), width=1.7)
        pr.text((cx, cy + 66), p.upper(), SEMI, 19.5, WHITE, track=1.4, bold=.2)
    # the two switches: rounded small print, the words beside the lever
    for p, words, side in (("Verb", ("plate", "room", "spring"), -1), ("Mod", ("off", "light", "deep"), 1)):
        lx, ly = LEVERS[p]
        pr.text((lx + side * 14, ly - 60), p.upper(), SEMI, 19.5, WHITE, track=1.6, bold=.2)
        for k, t in enumerate(words):
            pr.text((lx + side * 26, ly + (-27, 0, 27)[k]), t, SEMI, 18.5, WHITE, track=.5, anchor="rm" if side < 0 else "lm", bold=.15)
    # the name, a thin line, one plain word, our mark
    art = wordmark.art(WORD_W * K, blur=.9 * K)
    pr.paste(art, MID - art.width / K / 2, WORD_Y - art.height / K / 2)
    pr.note("Skyz wordmark", (MID - WORD_W / 2 + 4, WORD_Y - 48, MID + WORD_W / 2 - 4, WORD_Y + 48), None, WHITE, wide=True)
    d.line([(MID - 88, 476), (MID + 88, 476)], fill=WHITE + (255,), width=1.6)
    pr.text((MID, 492), "reverberator", SEMI, 18, WHITE, track=3.2, bold=.15)
    pr.mark(gc_mark, MID, 552, 104, WHITE)
    for p, t in (("Fav", "FAV"), ("Engage", "ON")):
        pr.text((FOOT[p][0], LED_Y - 28), t, SEMI, 19.5, WHITE, track=1.6, bold=.2)

    # ---- our deck ----------------------------------------------------------------------------------------------------
    d.rounded_rectangle([dx0 + 9, dy0 + 9, dx0 + dw - 9, dy0 + dh - 9], radius=13, outline=NAVY + (255,), width=1.2)
    names = (("DECAY", "MIX", "SHIMMER", "PRE-DELAY"), ("LOW", "HIGH", "VERB", "MOD"), ("SWELL", "DUCK", "LOW KEEP", "VOICE"), ("HOLD", "FAV", "ENGAGE", "SAVE FAV"))
    for c, col in enumerate(names):
        for r, t in enumerate(col):
            pr.text((COLS[c], ROWS[r] + NAME_DY), t, SEMI, 18.5, NAVY, track=1.1, bold=.2)
    x, y, sw, sh = SKY
    sc.screen(x + sw / 2, y + sh / 2, sw, sh, (12, 34, 58), bezel=6, height=.05, metal=.85, rough=.3, radius=9)
    skin.scene(sc, widgets, SEMI, window=GLASS, rim=(120, 138, 148), key=(38, 58, 74))
    return sc


def build_more(widgets):
    x0, y0, w, h = MORE
    sc = stomp3d.Scene(slabs=[dict(id="more", rect=list(MORE), height=.46, radius=26, **PALE_BOX)], styles=styles(), camera=CAM)
    pr = sc.print
    d = pr.d
    d.rounded_rectangle([x0 + 12, y0 + 12, x0 + w - 12, y0 + h - 12], radius=18, outline=NAVY + (255,), width=1.3)
    for r, t in enumerate(("WIDTH", "LEVEL", "SYNC", "TRAILS")):
        pr.text((MX, MROWS[r] + 49), t, SEMI, 20, NAVY, track=1.4, bold=.2)
    d.line([(340, 60), (340, 566)], fill=NAVY + (255,), width=1.2)
    x, y, sw, sh = MSKY
    sc.screen(x + sw / 2, y + sh / 2, sw, sh, (12, 34, 58), bezel=9, height=.06, metal=.85, rough=.3, radius=12)
    art = wordmark.art(150 * K, fill=NAVY)
    pr.paste(art, 505 - art.width / K / 2, 78 - art.height / K / 2)
    pr.note("Skyz wordmark", (434, 46, 576, 108), None, NAVY, wide=True)
    pr.mark(gc_mark, 1118, 80, 104, NAVY)
    for y, t in ((452, "The light on the horizon is DECAY, the clouds are VERB, the stars are SHIMMER."),
                 (486, "SYNC sets PRE-DELAY to a note value of the MPC's tempo."),
                 (520, "TRAILS lets the tail ring on when the pedal is switched off."),
                 (554, "SAVE FAV keeps the sound you hear for the FAV footswitch.")):
        pr.text((800, y), t, SEMI, 21, NAVY, track=.5, bold=.1)
    skin.scene(sc, widgets, SEMI, window=GLASS, rim=(120, 138, 148), key=(38, 58, 74))
    return sc
