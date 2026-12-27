#!/usr/bin/env python3
"""Skyz skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG) from code, plus screen previews.

  PEDAL   the sky-blue pedal (six knobs, VERB and MOD levers, FAV and ON footswitches) and our deck: four Q-Link columns
          and a small sky that follows DECAY, VERB and SHIMMER.
  MORE    our second box: one Q-Link column and the sky again, large.
  BENT    the circuit-bent board (tools/bent_board.py + tools/bent_spec.py), two Q-Link columns.

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>] [--scene <dir>] [--page more]
MIT, (c) 2026 GreasyCratez.
"""
import argparse
import json
import os
import shutil
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
from gen_ui import Obj, obj, dump_json, entry, component_definition, knob_overlay_data, menu_overlay_data, overlay_component  # noqa: E402
import bent_board  # noqa: E402
import bent_spec   # noqa: E402
import face3d as F  # noqa: E402
import stomp3d     # noqa: E402
import skin        # noqa: E402
import sky_art     # noqa: E402

CHASSIS = os.path.join(HERE, "chassis")
CHASSIS_MORE = os.path.join(HERE, "chassis_more")
FONT_SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
VALUE_COL = (226, 244, 252)

PARAMS = ["Level", "Decay", "Pre-Delay", "Low", "High", "Shimmer", "Mix", "Verb", "Mod", "Fav", "Engage",
          "Voice", "Hold", "Swell", "Duck", "Sync", "Low Keep", "Width", "Trails", "Save Fav",
          "Gravity", "Weather", "Leak", "Ice", "Rust", "Swarm", "Clock", "Bend"]
P = {n: i for i, n in enumerate(PARAMS)}
CHOICES = {"Verb": ["Plate", "Room", "Spring"], "Mod": ["Off", "Light", "Deep"], "Voice": ["Auto", "Oct Up", "Oct+5th", "Fifth", "Oct Down"],
           "Sync": ["Off", "1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4"],
           "Clock": ["DAY", "DUSK", "NIGHT"]}
BOOLS = ["Fav", "Engage", "Hold", "Trails", "Save Fav", "Bend"]

# Q-Link columns, top to bottom (column A = the most played). Save is a tap for the finger only: it is not automatable.
COLUMNS = [["Decay", "Mix", "Shimmer", "Pre-Delay"], ["Low", "High", "Verb", "Mod"], ["Swell", "Duck", "Low Keep", "Voice"], ["Hold", "Fav", "Engage"]]
MCOLUMNS = [["Width", "Level", "Sync", "Trails"]]

DEMO = {"Level": .5, "Decay": .45, "Pre-Delay": .10, "Low": .70, "High": .65, "Shimmer": 0, "Mix": .45, "Verb": 0, "Mod": .5, "Fav": 0, "Engage": 1,
        "Voice": 0, "Hold": 0, "Swell": 0, "Duck": 0, "Sync": 0, "Low Keep": 0, "Width": 100 / 150, "Trails": 1, "Save Fav": 0}
DEMO_TEXT = {"Level": "+0.0 dB", "Decay": "2.96 s", "Pre-Delay": "15 ms", "Low": "70 %", "High": "65 %", "Shimmer": "Off", "Mix": "45 %", "Verb": "Plate",
             "Mod": "Light", "Voice": "Auto", "Swell": "Off", "Duck": "Off", "Sync": "Off", "Low Keep": "Off", "Width": "100 %"}
# the sky's film strips: how many pictures of each
SKY_N, STAR_N, MSKY_N, MSTAR_N = 25, 13, 12, 8


def H(name):
    return "Parameter %d" % P[name]


def font(size):
    return ImageFont.truetype(FONT_SEMI, size)


def strip_of(frames):
    w, h = frames[0].size
    s = Image.new("RGBA", (w, h * len(frames)), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        s.paste(f, (0, i * h))
    return s


def _knob(p, x, y, ident=None, wy=None, size=F.DECK_KNOB):
    w = dict(kind="knob", param=p, cx=x, cy=y, wy=y + F.WIN_DY if wy is None else wy, size=size, style="deck", ww=F.WIN_W, wh=F.WIN_H)
    if ident:
        w["id"] = ident
    return w


def _key(p, x, y, off, on, ident=None, lit=(168, 208, 232), **kw):
    name = "".join(c for c in p.lower() if c.isalnum())
    w = dict(kind="button", param=p, cx=x, cy=y, w=104, h=48, sizes=[18.5], text=off, text_on=on, lit=lit, ink=(232, 244, 250),
             ink_on=(6, 24, 36), off="key_%s_off.png" % name, on="key_%s_on.png" % name, pad=10, pad_y=11, **kw)
    if ident:
        w["id"] = ident
    return w


RED = (255, 60, 48)


def face_widgets():
    wg = []
    for p, (x, y) in F.KNOBS.items():
        wg.append(dict(kind="knob", param=p, id="face " + p, cx=x, cy=y, wy=None, size=F.FACE_D, style="face"))
    for p, (x, y) in F.LEVERS.items():
        wg.append(dict(kind="lever", param=p, id="face " + p, cx=x, cy=y, pos=(1, 0, -1), s=.92, hw=dict(axis="y", patch=[66, 88, -4])))
    for p, (x, y) in F.FOOT.items():
        wg.append(dict(kind="led", param=p, id="lamp " + p, cx=x, cy=F.LED_Y, r=8.5, colors=[RED], off=(84, 22, 22), strip="led_%s.png" % p.lower(), frames=2))
        wg.append(dict(kind="stomp", param=p, id="face " + p, cx=x, cy=y, size=F.FOOT_D))
    for c, names in enumerate(COLUMNS):
        for r, p in enumerate(names):
            x, y = F.COLS[c], F.ROWS[r]
            if p == "Hold":
                wg.append(_key(p, x, y, "OFF", "HOLDING", "deck Hold", lit=(255, 196, 120)))
            elif p == "Fav":
                wg.append(_key(p, x, y, "OFF", "RECALLED", "deck Fav", lit=(255, 120, 104)))
            elif p == "Engage":
                wg.append(_key(p, x, y, "OFF", "ON", "deck Engage"))
            else:
                wg.append(_knob(p, x, y, "deck " + p))
    wg.append(_key("Save Fav", F.COLS[3], F.ROWS[3], "SAVE", None, "deck Save", momentary=True))
    return wg


def more_widgets():
    wg = []
    for r, p in enumerate(MCOLUMNS[0]):
        y = F.MROWS[r]
        wg.append(_key(p, F.MX, y, "OFF", "ON") if p == "Trails" else _knob(p, F.MX, y, wy=y + F.MWIN_DY, size=66))
    return wg


# ------------------------------------------------------------------------------------------------------------------
# TUI
# ------------------------------------------------------------------------------------------------------------------
R = "%d %d %d %d"
BGC = "ff121214"


def film_image(image, frames):
    return obj(("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", image), ("numFrames", frames), ("handleName", "Data"))


def sky_entries(pre, box, n, m):
    return [entry(pre + " " + p.lower(), "Image", film_image("%s_%s.png" % (pre, p.lower()), k), R % tuple(box), "No", "Hide", "Always", remap=[("Data", H(p))])
            for p, k in (("Decay", n), ("Shimmer", m), ("Verb", 3))]


def column_rect(widgets, params, pad=3, y1=None):
    """A Q-Link frame round one column."""
    b = [w.get("cell") or w["box"] for w in widgets if w["param"] in params]
    x0, y0 = min(v[0] for v in b) - pad, max(1, min(v[1] for v in b) - 3)
    y1 = y1 or max(v[1] + v[3] for v in b) + 3
    x1 = max(v[0] + v[2] for v in b) + pad
    return "%d %d %d %d" % (x0, y0, x1 - x0, y1 - y0)


def order(wg):
    return sorted(wg, key=lambda w: {"led": 0, "knob": 1, "lever": 2, "stomp": 3, "button": 4}[w["kind"]])


def build_tui(face, more, sky, msky, defs):
    defs = list(defs.items())
    defs.append(("knob overlay", overlay_component("KnobOverlay", knob_overlay_data(False), BGC)))
    defs.append(("menu overlay", overlay_component("MenuOverlay", menu_overlay_data(), BGC)))
    children = sky_entries("sky", sky, SKY_N, STAR_N) + [skin.entry_for(w, H, [("Data", H(w["param"]))]) for w in order(face)]
    mchildren = sky_entries("big", msky, MSKY_N, MSTAR_N) + [skin.entry_for(w, H, [("Data", H(w["param"]))]) for w in order(more)]
    deck = [w for w in face if w["cx"] > F.DECK[0]]
    rects = [column_rect(deck, c) for c in COLUMNS]
    mrects = [column_rect(more, c) for c in MCOLUMNS]
    tabs = [obj(("version", 1), ("tabName", "PEDAL"), ("fnKeyIndex", 0), ("fnKeySubIndex", 0),
                ("componentDefinition", component_definition([], children, BGC, bg_image="bg_pedal.png")), ("qlinkBoundsData", rects)),
            obj(("version", 1), ("tabName", "MORE"), ("fnKeyIndex", 1), ("fnKeySubIndex", 0),
                ("componentDefinition", component_definition([], mchildren, BGC, bg_image="bg_more.png")), ("qlinkBoundsData", mrects))]
    bdefs, bchildren, brects = bent_board.tui_page(bent_spec.SPEC, H)
    defs.extend(bdefs.items())
    tabs.append(obj(("version", 1), ("tabName", "BENT"), ("fnKeyIndex", 2), ("fnKeySubIndex", 0),
                    ("componentDefinition", component_definition([], bchildren, BGC, bg_image="bg_bent.png")),
                    ("qlinkBoundsData", brects)))
    replacements = [obj(("key", H(n)), ("value", list(c))) for n, c in CHOICES.items()]
    replacements += [obj(("key", H(n)), ("value", ["Off", "On"])) for n in BOOLS]
    seen, uniq = set(), []
    for k, v in defs:
        if k not in seen:
            seen.add(k)
            uniq.append((k, v))
    page = obj(("version", 1),
               ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                            ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in uniq]))),
               ("replacementStrings", replacements),
               ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("tabs", tabs))
    return obj(("pageData", page)), rects, mrects


def build_qlinks():
    def qmap(cols):
        m = {}
        for c, params in enumerate(cols):
            for r, p in enumerate(params):
                m[13 + c - 4 * r] = P[p]
        return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))

    pages = [COLUMNS, MCOLUMNS, bent_spec.qlink_columns(bent_spec.SPEC)]
    entries = [obj(("Tab", i + 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap(c))) for i, c in enumerate(pages)]
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))),
               ("Program Mode Q-Links", qmap(COLUMNS)))


# ------------------------------------------------------------------------------------------------------------------
def render_preview(bg, wg, assets, sky, qrect=None, demo=None, text=None):
    norm = lambda p: float((demo or {}).get(p, DEMO.get(p, 0)))  # noqa: E731
    im = bg.convert("RGBA")
    pre, box, n, m = sky
    for p, k in (("Decay", n), ("Shimmer", m), ("Verb", 3)):
        im.alpha_composite(stomp3d.frame(assets["%s_%s.png" % (pre, p.lower())], int(round(norm(p) * (k - 1))), k), tuple(box[:2]))
    for w in order(wg):
        skin.preview(im, w, assets, norm, {**DEMO_TEXT, **(text or {})}.get(w["param"], ""), font(21), VALUE_COL)
    if qrect:
        d = ImageDraw.Draw(im)
        x, y, w_, h = map(int, qrect.split())
        d.rounded_rectangle([x, y, x + w_, y + h], radius=10, outline=(255, 162, 26, 255), width=3)
    return im


def check_params(params_json):
    with open(params_json, encoding="utf-8") as f:
        params = json.load(f)["params"]
    names = [p["name"] for p in params]
    if names != PARAMS:
        sys.exit("make_skin: the plugin's parameters are %s, the skin expects %s" % (names, PARAMS))
    for p in params:
        if p["name"] in CHOICES and p.get("choices") and p["choices"] != CHOICES[p["name"]]:
            sys.exit("make_skin: choices of %s differ: %s" % (p["name"], p["choices"]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    ap.add_argument("--scene", help="only write the 3D scene for tools/stomp3d/bake.py into this folder")
    ap.add_argument("--page", default="", help="which scene: '' (PEDAL) or more")
    a = ap.parse_args()
    check_params(a.params)
    if a.scene:
        (F.build_more(more_widgets()) if a.page == "more" else F.build(face_widgets())).export(a.scene)
        return
    ch, mch = stomp3d.Chassis(CHASSIS), stomp3d.Chassis(CHASSIS_MORE)
    face, more = skin.place(ch, face_widgets()), skin.place(mch, more_widgets())
    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    os.makedirs(a.out)
    assets = {}

    def save(name, im):
        assets[name] = im
        im.save(os.path.join(a.out, name), optimize=True)

    line = dict(color=(252, 253, 254), edge=(0, 0, 0, 210), r0=.30, r1=1.0)
    for w in more:
        if w["kind"] == "knob":
            w["strip"] = "ptr_more_%d.png" % w["size"]
    skin.save_parts(ch, face, save, {"face": dict(line, width=5.6), "deck": dict(line, width=4.2)}, FONT_SEMI)
    skin.save_parts(mch, more, save, {"deck": dict(line, width=4.8)}, FONT_SEMI)

    def sky_strips(pre, box, n, m):
        w, h = box[2:]
        base = strip_of([sky_art.sky(w, h, i / (n - 1)) for i in range(n)]).convert("RGB")
        save("%s_decay.png" % pre, base.convert("RGBA"))
        save("%s_shimmer.png" % pre, strip_of([sky_art.stars(w, h, i / (m - 1)) for i in range(m)]))
        save("%s_verb.png" % pre, strip_of([sky_art.clouds(w, h, i) for i in range(3)]))

    x, y, w, h = F.SKY
    sky = ch.rect(x + 2, y + 2, w - 4, h - 4)
    x, y, w, h = F.MSKY
    msky = mch.rect(x + 3, y + 3, w - 6, h - 6)
    sky_strips("sky", sky, SKY_N, STAR_N)
    sky_strips("big", msky, MSKY_N, MSTAR_N)
    bg, mbg = ch.background(), mch.background()
    bg.convert("RGB").save(os.path.join(a.out, "bg_pedal.png"), optimize=True)
    mbg.convert("RGB").save(os.path.join(a.out, "bg_more.png"), optimize=True)
    bg_bent = bent_board.render_page(bent_spec.SPEC)
    bg_bent.save(os.path.join(a.out, "bg_bent.png"), optimize=True)
    for n, im in bent_board.make_assets(bent_spec.SPEC).items():
        save(n, im)
    defs = dict(skin.defs(face, VALUE_COL, height=26.0))
    defs.update(skin.defs(more, VALUE_COL, height=26.0))
    tui, rects, mrects = build_tui(face, more, sky, msky, defs)
    for name, data in (("TUI.json", tui), ("Q-Links.json", build_qlinks())):
        with open(os.path.join(a.out, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(dump_json(data) + "\n")

    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        s, m = ("sky", sky, SKY_N, STAR_N), ("big", msky, MSKY_N, MSTAR_N)
        fav = {"Verb": .5, "Decay": .9, "Shimmer": .62, "Mix": .68, "Pre-Delay": .3, "Fav": 1, "Mod": 1, "Swell": .25}
        ftext = {"Verb": "Room", "Decay": "23.9 s", "Shimmer": "62 %", "Mix": "68 %", "Pre-Delay": "62 ms", "Mod": "Deep", "Swell": "0.16 s"}
        spring = {"Verb": 1, "Decay": .3, "Mod": 0, "Engage": 0, "Hold": 1, "Low": 0, "High": 1, "Mix": 1}
        stext = {"Verb": "Spring", "Decay": "1.52 s", "Mod": "Off", "Low": "0 %", "High": "100 %", "Mix": "100 %"}
        for name, q, demo, text in (("PEDAL (clean)", None, None, None), ("PEDAL", rects[0], None, None), ("PEDAL (favourite)", rects[3], fav, ftext),
                                    ("PEDAL (spring, off)", rects[2], spring, stext)):
            render_preview(bg, face, assets, s, q, demo, text).convert("RGB").save(os.path.join(a.preview, "Skyz - %s.png" % name))
        for name, q, demo in (("MORE", mrects[0], None), ("MORE (clean)", None, {"Verb": .5, "Decay": .8, "Shimmer": .7})):
            render_preview(mbg, more, assets, m, q, demo).convert("RGB").save(os.path.join(a.preview, "Skyz - %s.png" % name))
        bent_board.page_with_widgets(bg_bent, bent_spec.SPEC, assets, bent_spec.DEMO).convert("RGB").save(os.path.join(a.preview, "Skyz - BENT.png"))
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    raw = sum(im.width * im.height * 4 for im in assets.values()) + 3 * 1280 * 628 * 4
    print("make_skin: %d files, %.1f KB, %.1f MB unpacked" % (len(os.listdir(a.out)), total / 1024, raw / 1048576))


if __name__ == "__main__":
    main()
