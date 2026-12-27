"""bent_spec.py - Skyz's BENT page: what goes on the daybreak board (drawn by tools/bent_board.py, the family's shared
board; this file only says what is on this plugin's board).

The board is the reverb's insides: one processor, three memory chips (one per reverb), a clock crystal and a small spring
tank. The bends:
  GRAVITY   a wire that pulls the shimmer's pitch pin down     -> what comes back is a little lower every lap
  WEATHER   a loose shield, open to the wind                   -> gusts blow through the tank
  LEAK      a memory chip bleeding into itself                 -> the tank distorts and sings along
  ICE       a finger of ice on the address lines               -> a grain sticks and repeats
  RUST      the spring tank's rusty corner                     -> every hit rattles
  SWARM     three taps let loose                               -> the tail beats like wings
  CLOCK     DAY / DUSK / NIGHT: the crystal's divider          -> slower, darker, longer
  BEND      the toggle that switches all of it in (down = the stock reverb)
Daybreak (pale peach fading to blue, dark print) solder mask, a swallow in the copper, REV GC-136.

Q-Links in COLUMNS (the house direction): the shared bent_board.py draws two rows of four panels, so this file
registers a two-column layout at run time (as other plugins of the family do); bent_board.py stays byte-identical.
"""
from PIL import Image, ImageDraw

import bent_board as bb

# ---- daybreak mask and swallow mascot, registered at run time ----------------------------------------------------
bb.MASKS["daybreak"] = dict(sub=(112, 134, 158), pour=(238, 206, 186), hi=(242, 214, 196), hi2=(170, 196, 214), hatch=(142, 166, 190),
                            panel=(24, 40, 58), line=(38, 52, 72), dim=(34, 48, 72), edge=(84, 104, 128), bevel=(222, 232, 240))

# a pale board is printed and scribbled on in dark blue
NIGHT = (34, 48, 72)
for _f in (bb.silk_text, bb.silk_rect):
    _f.__defaults__ = tuple(NIGHT if v == bb.SILK else v for v in _f.__defaults__)
bb.SILK = bb.PAINT = NIGHT

_mascot = bb.mascot_mask


def _mascot_mask(kind, x, y, s=1.0):
    if kind != "swallow":
        return _mascot(kind, x, y, s)
    m = Image.new("L", (bb.W * bb.K, bb.H * bb.K), 0)
    d = ImageDraw.Draw(m)
    at = lambda px, py: (bb.P(x + px * s), bb.P(y + py * s))  # noqa: E731
    poly = lambda pts, fill=255: d.polygon([at(*p) for p in pts], fill=fill)  # noqa: E731
    curve = lambda a, b, c, e: [tuple(q) for q in bb.bezier(a, b, c, e, 30)]  # noqa: E731
    # diving to the lower right: beak and head, body, two long swept wings, the forked tail
    poly(curve((168, 128), (150, 104), (128, 92), (104, 84)) + curve((104, 84), (84, 78), (66, 74), (52, 66))
         + curve((52, 66), (70, 96), (104, 128), (142, 134)) + [(168, 128)])                                        # body with beak
    poly(curve((122, 92), (128, 48), (112, 8), (70, -44)) + curve((70, -44), (74, 4), (76, 44), (84, 84)))             # near wing
    poly(curve((92, 112), (58, 124), (10, 128), (-52, 108)) + curve((-52, 108), (-6, 100), (34, 86), (66, 78)))        # far wing
    poly(curve((60, 70), (36, 54), (10, 40), (-34, 34)) + curve((-34, 34), (0, 48), (24, 62), (50, 80)))               # tail, two streamers
    poly(curve((60, 68), (46, 46), (30, 18), (2, -12)) + curve((2, -12), (22, 26), (36, 52), (52, 76)))
    d.ellipse([at(133, 105), at(141, 113)], fill=0)                                                                     # eye
    d.line([at(150, 129), at(134, 126), at(122, 117)], fill=0, width=bb.PW(2.6 * s))                                    # throat
    return m, [], []


bb.mascot_mask = _mascot_mask

# ---- the two-column layout --------------------------------------------------------------------------------------
COL_X = (40, 962)                 # left / right column of panels
ROW_Y = (44, 186, 328, 470)       # the four panels of a column, top to bottom


def _slot_box(row, col):
    """row 0 = the left column (spec "top"), row 1 = the right column (spec "bottom"); col = place, top to bottom."""
    return COL_X[row], ROW_Y[col], bb.SLOT_W, bb.SLOT_H


def _qlink_rects():
    return ["%d %d %d %d" % (x - 6, ROW_Y[0] - 6, bb.SLOT_W + 12, ROW_Y[3] + bb.SLOT_H - ROW_Y[0] + 12) for x in COL_X]


_layout = bb.control_layout


def _control_layout(ctl, row, col):
    out = _layout(ctl, row, col)
    for wd in out:
        if wd["kind"] == "bseg":                                  # the shared board's 40 px segments: finger size
            wd.update(y=wd["y"] - 4, h=48)
    return out


bb.control_layout = _control_layout
bb.slot_box = _slot_box
bb.qlink_rects = _qlink_rects
bb.SLOT_X = list(COL_X)


def qlink_columns(spec):
    return [[c["param"] for c in spec["top"]], [c["param"] for c in spec["bottom"]]]


LPAD = bb.SLOT_W + 14
RPAD = -14


def lpad(k):
    return (COL_X[0] + LPAD, ROW_Y[k] + bb.SLOT_H + 14)


def rpad(k):
    return (COL_X[1] + RPAD, ROW_Y[k] - 14)


# ---- the parts ----------------------------------------------------------------------------------------------------

def spring_tank(d, x, y, w, h):
    """The little steel tank: an open pan with three springs."""
    d.rounded_rectangle([bb.P(x), bb.P(y), bb.P(x + w), bb.P(y + h)], radius=bb.P(5), fill=(150, 158, 166), outline=(84, 92, 102), width=bb.PW(1.6))
    d.rounded_rectangle([bb.P(x + 8), bb.P(y + 7), bb.P(x + w - 8), bb.P(y + h - 7)], radius=bb.P(3), fill=(70, 78, 88), outline=(52, 58, 66), width=bb.PW(1))
    for k in range(3):
        yy = y + h * (k + 1) / 4
        x0, x1 = x + 22, x + w - 22
        n = 34 + 3 * k
        coil = [(x0 + (x1 - x0) * i / (n * 2), yy + (-3.6 if i % 2 else 3.6)) for i in range(n * 2 + 1)]
        d.line(bb.pts(coil), fill=(214, 220, 226), width=bb.PW(1.5))
        for q in (x0 - 5, x1 + 5):
            d.ellipse([bb.P(q - 4), bb.P(yy - 4), bb.P(q + 4), bb.P(yy + 4)], fill=(196, 160, 90), outline=(90, 70, 40), width=bb.PW(1))
    d.ellipse([bb.P(x + w - 34), bb.P(y + h - 18), bb.P(x + w - 6), bb.P(y + h + 1)], fill=(158, 84, 40))                # rust
    d.ellipse([bb.P(x + w - 20), bb.P(y + h - 28), bb.P(x + w - 4), bb.P(y + h - 12)], fill=(176, 100, 50))


CPU = (484, 176)
MEM = ((436, 322), (540, 322), (644, 322))
TANK = (430, 420, 330, 68)
XTAL = (640, 150)


def parts(d, lyr):
    _ = lyr
    bb.dip(d, CPU[0], CPU[1], 20, 150, 54, ("SKY-24", "REVERB"))
    bb.silk_text(d, (CPU[0] + 90, CPU[1] - 46), "U1", 14)
    for (x, y), t in zip(MEM, ("PLATE", "ROOM", "SPRING")):
        bb.dip(d, x, y, 8, 74, 38, (t,), socket=False, print_size=13)
    bb.crystal(d, XTAL[0], XTAL[1], "24.576")
    bb.silk_text(d, (XTAL[0] - 10, XTAL[1] + 16), "Y1", 13)
    spring_tank(d, *TANK)
    bb.electrolytic(d, 856, 232, 17, "C9")
    bb.resistor(d, 800, 904, 296)
    bb.silk_text(d, (836, 310), "R6 10k", 13)
    bb.ceramic(d, 760, 262, 10, "22p")
    bb.led(d, 424, 560, 8)


SPEC = dict(
    mask="daybreak",
    title="SKYZ",
    rev="REV GC-136",
    mascot=("swallow", 740, 92, 0.70),
    seed=136,
    top=[
        dict(kind="knob", param="Gravity", name="Gravity", pad_dx=LPAD, to=(CPU[0] - 68, CPU[1] + 40),
             path=[lpad(0), (376, lpad(0)[1]), (392, lpad(0)[1] + 16), (392, 232), (CPU[0] - 68, 232), (CPU[0] - 68, CPU[1] + 40)]),
        dict(kind="knob", param="Weather", name="Weather", pad_dx=LPAD, to=(MEM[0][0] - 28, MEM[0][1] - 32),
             path=[lpad(1), (372, lpad(1)[1]), (392, 270), (MEM[0][0] - 28, 270), (MEM[0][0] - 28, MEM[0][1] - 32)]),
        dict(kind="knob", param="Leak", name="Leak", pad_dx=LPAD, to=(MEM[0][0] - 28, MEM[0][1] + 32),
             path=[lpad(2), (366, lpad(2)[1]), (386, 380), (MEM[0][0] - 28, 380), (MEM[0][0] - 28, MEM[0][1] + 32)]),
        dict(kind="knob", param="Ice", name="Ice", pad_dx=LPAD, to=(366, 520),
             path=[lpad(3), (352, lpad(3)[1]), (366, lpad(3)[1] - 14), (366, 520)]),
    ],
    bottom=[
        dict(kind="knob", param="Rust", name="Rust", pad_dx=RPAD, to=(774, 454),
             path=[rpad(0), (934, rpad(0)[1]), (926, 46), (926, 380), (910, 396), (800, 396), (784, 412), (784, 444), (774, 454)]),
        dict(kind="knob", param="Swarm", name="Swarm", pad_dx=RPAD, to=(904, 296),
             path=[rpad(1), (904, rpad(1)[1] + 44), (904, 296)]),
        dict(kind="seg", param="Clock", name="Clock", options=["DAY", "DUSK", "NIGHT"]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(CPU[0] - 20, CPU[1] + 40), (CPU[0] - 20, 262), (MEM[1][0] - 28, 262), (MEM[1][0] - 28, MEM[1][1] - 32)],
        [(CPU[0] + 10, CPU[1] + 40), (CPU[0] + 10, 248), (MEM[2][0] - 28, 248), (MEM[2][0] - 28, MEM[2][1] - 32)],
        [(CPU[0] + 40, CPU[1] + 40), (CPU[0] + 40, 234), (MEM[2][0] + 10, 234), (MEM[2][0] + 10, MEM[2][1] - 32)],
        [(CPU[0] + 80, CPU[1] - 24), (610, 150)],
        [(MEM[2][0] - 10, MEM[2][1] + 32), (MEM[2][0] - 10, 418)],
        [(MEM[1][0] + 10, MEM[1][1] + 32), (MEM[1][0] + 10, 418)],
    ],
    parts=parts,
    tape=[(MEM[1][0], MEM[1][1] - 2, 52, 18, -14, 5)],
    wires=[
        ((CPU[0] + 55, CPU[1] - 40), (580, 76), (650, 70), (XTAL[0] + 26, XTAL[1] - 6), (240, 240, 240)),
        ((MEM[0][0] + 10, MEM[0][1] + 34), (470, 402), (580, 396), (MEM[2][0] + 28, MEM[2][1] + 34), (232, 176, 30)),
        ((840, 238), (826, 262), (812, 270), (800, 296), (30, 120, 210)),
    ],
    leads=[((366, 520), (430, 470), 270, 60, (216, 40, 40), 60)],
    glue=[(MEM[0][0] - 40, MEM[0][1] + 2, 13, 10)],
    kapton=[(XTAL[0], XTAL[1] - 2, 26, 15, 12, 21)],
    sticker=(560, 520),
    notes=[
        (396, 92, "down it goes", 19, -4),
        (584, 188, "slow it", 19, 4),
        (692, 330, "loose!", 19, -5),
        (790, 470, "oxide", 19, 5),
        (806, 338, "wings", 19, -4),
        (384, 420, "brr", 19, 3),
        (846, 446, "fly low", 19, -6),
    ],
    arrows=[],
    skulls=[(350, 60, 10)],
    stars=[(940, 420), (352, 560), (690, 540)],
    tag=(828, 500),
    legend=(560, 562),
)

PRODUCT = "Skyz"
TABS = ["PEDAL", "MORE", "BENT"]
ACTIVE = 2
DEMO = {"Gravity": (0.7, "70 %"), "Weather": (0.4, "40 %"), "Leak": (0.0, "Off"), "Ice": (0.55, "55 %"),
        "Rust": (0.3, "30 %"), "Swarm": (0.45, "45 %"), "Clock": (1, ""), "Bend": (1, "")}
