"""sky_art.py - the small window on the deck: a calm sky that follows the sound. Nothing moves by itself.
  sky(w, h, t)          t 0..1 = DECAY: a thin strip of evening light at 0, a wide sunrise at 1
  clouds(w, h, verb)    PLATE: thin high veils. ROOM: a bank of round clouds low on the horizon. SPRING: rows of ripples
  stars(w, h, t)        t 0..1 = SHIMMER: stars that come out, higher up first
All shapes are made here from noise with fixed seeds. MIT, (c) 2026 GreasyCratez."""
import numpy as np
from PIL import Image, ImageFilter


def _noise(w, h, sx, sy, seed, octaves=4):
    r = np.random.default_rng(seed)
    out, amp = np.zeros((h, w)), 1.0
    for k in range(octaves):
        gw, gh = max(2, int(w / sx * 2 ** k) + 2), max(2, int(h / sy * 2 ** k) + 2)
        g = Image.fromarray((r.random((gh, gw)) * 255).astype(np.uint8))
        out += amp * np.asarray(g.resize((w, h), Image.BICUBIC), float) / 255
        amp *= .5
    return (out - out.min()) / (out.max() - out.min())


def _mix(a, b, t):
    return a + (b - a) * t[..., None]


def sky(w, h, t):
    y = np.repeat(np.linspace(0, 1, h)[:, None], w, 1)
    x = np.repeat(np.linspace(-1, 1, w)[None, :], h, 0)
    top = np.array([10, 38, 74]) * (1 - t) + np.array([20, 92, 150]) * t
    low = np.array([16, 70, 112]) * (1 - t) + np.array([96, 184, 214]) * t
    im = _mix(np.ones((h, w, 3)) * top, np.ones((h, w, 3)) * low, y ** 1.5)
    # the light on the horizon: thin and far away, then wide and warm
    reach = .07 + .50 * t
    band = np.exp(-((1 - y) / reach) ** 1.25)
    side = np.exp(-(x / (.42 + 1.1 * t)) ** 2)
    im = _mix(im, np.ones((h, w, 3)) * np.array([255, 176, 112]), np.clip(band * side * (.55 + .30 * t), 0, 1))
    core = np.exp(-((1 - y) / (.05 + .20 * t)) ** 1.4) * np.exp(-(x / (.16 + .40 * t)) ** 2)
    im = _mix(im, np.ones((h, w, 3)) * np.array([255, 240, 204]), np.clip(core * (.55 + .40 * t), 0, 1))
    im += np.random.default_rng(3).normal(0, .8, im.shape[:2])[..., None]          # no banding
    return Image.fromarray(np.clip(im, 0, 255).astype(np.uint8)).convert("RGBA")


def clouds(w, h, verb):
    y = np.repeat(np.linspace(0, 1, h)[:, None], w, 1)
    if verb == 0:
        n = _noise(w, h, w / 2.2, h / 4.5, 11, 4)
        a = np.clip((n - .50) * 2.2, 0, 1) * np.exp(-((y - .34) / .26) ** 2) * .62
        lit = .55 + .45 * y
    elif verb == 1:
        u = min(h, 150)                                     # clouds keep a natural size in the tall picture
        Y, X = np.mgrid[0:h, 0:w] / u
        H = h / u
        r = np.random.default_rng(21)
        f = np.zeros((h, w))
        for cx in np.linspace(0, w / u, max(3, int(w / u / 1.05))) + r.normal(0, .12, max(3, int(w / u / 1.05))):
            base, size = H - .20 - .05 * r.random(), .20 + .20 * r.random()
            for k in range(12):
                px, q = cx + size * r.normal(0, .95), size * (.30 + .42 * r.random())
                py = base - q * .5 - size * .45 * r.random() * max(0.0, 1 - abs(px - cx) / size)
                d = np.sqrt((X - px) ** 2 + ((Y - py) * 1.15) ** 2) / q
                f = np.maximum(f, np.clip(1.15 - d, 0, 1) * np.clip((base + .06 - Y) * 8, 0, 1))
        n = _noise(w, h, u * .30, u * .24, 5, 5)
        g = f + (n - .5) * .55 * np.clip(f * 4, 0, 1)
        a = np.clip((g - .16) * 4.2, 0, 1)
        soft = np.asarray(Image.fromarray((np.clip(g, 0, 1) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(u * .035)), float) / 255
        up = np.roll(soft, int(u * .07), 0)                 # lit from above, grey underneath
        lit = np.clip(.62 + 2.1 * (soft - up) + .30 * (n - .5), 0, 1)
        a *= .86
    else:
        n = _noise(w, h, w / 3.0, h / 1.6, 33, 3)
        x = np.repeat(np.arange(w)[None, :], h, 0) / h
        rip = .5 + .5 * np.sin(2 * np.pi * (x * 3.0 * h / min(h, 150) + y * 3.2 * h / min(h, 150) + 1.6 * n))
        a = np.clip(rip * 1.35 - .42, 0, 1) * np.clip((n - .28) * 2.2, 0, 1) * np.exp(-((y - .40) / .27) ** 2) * .72
        lit = .6 + .4 * y
    rgb = _mix(np.ones((h, w, 3)) * np.array([126, 162, 190]), np.ones((h, w, 3)) * np.array([246, 250, 252]), np.clip(lit, 0, 1))
    im = Image.fromarray(np.dstack([rgb, np.clip(a, 0, 1) * 255]).astype(np.uint8), "RGBA")
    return im.filter(ImageFilter.GaussianBlur(.8))


def stars(w, h, t):
    S = 3
    im = np.zeros((h * S, w * S))
    r = np.random.default_rng(7)
    n = int(w * h / 900)
    yy, xx = np.mgrid[-9:10, -9:10]
    for k in range(n):
        px, py, big = r.random(), r.random() ** 1.6 * .74, r.random()
        on = np.clip((t * 1.25 - k / n) * 5, 0, 1)
        if on <= 0:
            continue
        cx, cy = int(10 + px * (w * S - 21)), int(10 + py * (h * S - 21))
        s = 1.1 + 1.5 * big ** 3
        g = np.exp(-(xx ** 2 + yy ** 2) / (2 * s * s)) + (.35 * big ** 4) * np.exp(-(xx ** 2 + yy ** 2) / 30)
        im[cy - 9:cy + 10, cx - 9:cx + 10] = np.maximum(im[cy - 9:cy + 10, cx - 9:cx + 10], g * on * (.45 + .55 * big))
    a = Image.fromarray((np.clip(im, 0, 1) * 255).astype(np.uint8)).resize((w, h), Image.LANCZOS)
    out = Image.new("RGBA", (w, h), (236, 246, 255, 0))
    out.putalpha(a)
    return out


if __name__ == "__main__":
    p = Image.new("RGB", (680, 1000), (30, 30, 30))
    y = 8
    for t, v, q in ((0, 0, 0), (.45, 0, .5), (.45, 1, 0), (.9, 1, 1), (.6, 2, .3), (1, 2, 1)):
        a = sky(640, 78, t)
        a.alpha_composite(stars(640, 78, q))
        a.alpha_composite(clouds(640, 78, v))
        p.paste(a, (20, y))
        y += 88
    a = sky(640, 300, .7)
    a.alpha_composite(stars(640, 300, .6))
    a.alpha_composite(clouds(640, 300, 1))
    p.paste(a, (20, y))
    p.save("build/sky.png")
