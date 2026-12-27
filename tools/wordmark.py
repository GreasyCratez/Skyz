"""wordmark.py - "Skyz" in our own flowing brush script: every letter is a few pen strokes (a smooth line through points,
each with the width of the brush there). No font file.
MIT, (c) 2026 GreasyCratez."""
import math

from PIL import Image, ImageDraw, ImageFilter

SLANT = .24                # how far the letters lean, per unit of height
# (x, y, width); capitals start at 0, small letters at 44, the baseline is 100
STROKES = [
    # S: one long curl, thin where it starts and ends
    [(66, 22, 4), (62, 8, 6), (48, 0, 8), (31, 5, 10), (24, 21, 12), (32, 37, 15), (47, 52, 17), (53, 71, 16), (45, 90, 12), (27, 100, 9), (8, 95, 7), (0, 81, 6), (6, 71, 4)],
    # k: the stem, then the bow and the leg that runs on into the y
    [(84, 62, 3), (97, 34, 5), (103, 10, 6), (98, -4, 7), (90, 4, 9), (85, 32, 13), (83, 66, 15), (82, 99, 13)],
    [(83, 76, 5), (95, 54, 7), (108, 45, 9), (117, 51, 10), (112, 64, 9), (96, 71, 7), (104, 82, 12), (113, 96, 12), (125, 97, 8), (137, 82, 5), (146, 58, 4)],
    # y: the cup, then the long tail with its loop
    [(146, 46, 8), (142, 62, 13), (141, 82, 14), (149, 97, 10), (163, 92, 7), (176, 72, 6), (182, 50, 6)],
    [(184, 45, 10), (179, 70, 14), (173, 98, 13), (163, 126, 10), (146, 143, 8), (130, 138, 6), (134, 124, 5), (156, 110, 4), (184, 97, 4), (202, 80, 4)],
    # z: over, down, and a swash that carries on under nothing
    [(199, 58, 6), (207, 46, 9), (219, 48, 11), (232, 53, 10), (239, 50, 8), (229, 68, 8), (212, 88, 8), (203, 98, 9), (217, 93, 11), (231, 99, 11), (246, 99, 8), (264, 86, 5), (280, 64, 3)],
]


def _curve(pts, step=.35):
    """Catmull-Rom through the points, widths too."""
    p = [pts[0]] + list(pts) + [pts[-1]]
    out = []
    for i in range(1, len(p) - 2):
        a, b, c, d = p[i - 1:i + 3]
        n = max(2, int(math.dist(b[:2], c[:2]) / step))
        for k in range(n):
            t = k / n
            out.append(tuple(.5 * (2 * b[j] + (c[j] - a[j]) * t + (2 * a[j] - 5 * b[j] + 4 * c[j] - d[j]) * t * t
                                   + (3 * b[j] - a[j] - 3 * c[j] + d[j]) * t ** 3) for j in range(3)))
    out.append(tuple(pts[-1]))
    return out


def mask(width):
    """The word as an "L" mask `width` px wide."""
    dots = [(x + (100 - y) * SLANT, y, w) for s in STROKES for x, y, w in _curve(s)]
    x0, x1 = min(x - w / 2 for x, _, w in dots), max(x + w / 2 for x, _, w in dots)
    y0, y1 = min(y - w / 2 for _, y, w in dots), max(y + w / 2 for _, y, w in dots)
    s = 4.0 * width / (x1 - x0)
    im = Image.new("L", (int((x1 - x0) * s) + 8, int((y1 - y0) * s) + 8), 0)
    d = ImageDraw.Draw(im)
    for x, y, w in dots:
        cx, cy, r = (x - x0) * s + 4, (y - y0) * s + 4, w * s / 2
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
    return im.resize((int(width), int(round(im.height * width / im.width))), Image.LANCZOS)


def art(width, fill=(250, 252, 253), shade=(4, 58, 82), blur=0.0):
    """RGBA: the white word, with a whisper of shade under it when blur > 0."""
    m = mask(width)
    pad = int(blur * 3) + 2
    im = Image.new("RGBA", (m.width + 2 * pad, m.height + 2 * pad), tuple(shade) + (0,))
    if blur:
        a = Image.new("L", im.size, 0)
        a.paste(m.point(lambda v: int(v * .55)), (pad, pad + int(blur)))
        im.putalpha(a.filter(ImageFilter.GaussianBlur(blur)))
    top = Image.new("RGBA", im.size, tuple(fill) + (0,))
    a = Image.new("L", im.size, 0)
    a.paste(m, (pad, pad))
    top.putalpha(a)
    im.alpha_composite(top)
    return im


if __name__ == "__main__":
    p = Image.new("RGB", (1000, 640), (0, 140, 178))
    w = art(900)
    p.paste(w, (50, 40), w)
    p.save("build/word.png")
