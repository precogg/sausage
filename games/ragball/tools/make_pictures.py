#!/usr/bin/env python3
"""Paint what is behind the stands of each arena, assets/venue/*.png. Any 1024 x 256 picture that repeats sideways will do."""
import math, random, struct, zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "assets" / "venue"
W, H = 1024, 256


def save(name, paint):
    rows = []
    for y in range(H):
        rows.append(b"\0" + b"".join(bytes(min(255, max(0, round(c * 255))) for c in paint(x, y)) + b"\xff" for x in range(W)))
    def chunk(kind, data): return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    head = struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)
    (OUT / f"{name}.png").write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))


def mix(a, b, k): return tuple(p + (q - p) * k for p, q in zip(a, b))
def steps(k, n): return math.floor(k * n) / n


def ridge(seed, base, height, waves):
    """A line of hills that meets itself."""
    r = random.Random(seed)
    parts = [(n, r.uniform(0, math.tau), r.uniform(.5, 1) / (1 + i * .6)) for i, n in enumerate(waves)]
    top = sum(p[2] for p in parts)
    return [base - height * (sum(a * math.sin(math.tau * n * x / W + o) for n, o, a in parts) / top * .5 + .5) for x in range(W)]


far, mid, near = ridge(1, 170, 60, (3, 5, 9)), ridge(2, 195, 45, (4, 7, 11)), ridge(3, 222, 30, (5, 9, 17))
def meadow(x, y):
    if y > near[x]: return (.27, .52, .27)
    if y > mid[x]: return (.38, .62, .40)
    if y > far[x]: return (.55, .74, .62)
    cloud = sum(max(0, 1 - ((((x - cx + W / 2) % W) - W / 2) / w) ** 2 - ((y - cy) / h) ** 2) for cx, cy, w, h in CLOUDS)
    sky = mix((.36, .66, .93), (.80, .92, .97), steps(y / 170, 12))
    return mix(sky, (1, 1, 1), .92) if cloud > .12 else sky
r = random.Random(7)
CLOUDS = [(cx + dx, cy + abs(dx) * .12, w, w * .34) for cx, cy, s in ((150, 70, 34), (430, 45, 26), (690, 85, 40), (900, 50, 24)) for dx, w in ((-s, s), (0, s * 1.4), (s, s * .9))]
save("meadow", meadow)

houses, x = [], 0
while x < W:
    w = min(r.randint(22, 60), W - x)
    houses.append((x, w, r.randint(70, 185), r.random()))
    x += w
column = [h for h in houses for _ in range(h[1])]
lit = {(i, j): r.random() for i in range(W // 6 + 1) for j in range(H // 8 + 1)}
def neon(x, y):
    hx, w, top, hue = column[x]
    if y > top:
        if y - top < 2: return mix((.1, .95, 1), (1, .2, .8), hue)
        if 3 < x - hx < w - 3 and x % 6 in (1, 2, 3) and y % 8 in (2, 3, 4, 5) and lit[x // 6, y // 8] > .62: return mix((1, .82, .4), (.35, .9, 1), lit[x // 6, y // 8] * 2.6 - 1.6)
        return (.07, .05, .16)
    for cx in (256, 768):
        d = math.hypot(x - cx, y - 110)
        if d < 62 and not (y > 100 and (y - 100) % 14 < (y - 100) / 7): return mix((1, .85, .35), (1, .2, .55), (y - 48) / 124)
    return mix((.10, .05, .26), (.62, .16, .50), steps(max(0, y / 190), 14))
save("neon", neon)

peaks = [(r.randint(0, W), r.randint(60, 130), r.uniform(1.0, 1.7)) for _ in range(13)]
def frost(x, y):
    best = None
    for i, (px, top, slope) in enumerate(peaks):
        dx = ((x - px + W / 2) % W) - W / 2
        jag = 5 * math.sin(dx * .23 + i) + 3 * math.sin(dx * .61 + i * 2)
        if y > top + abs(dx) * slope * .8 + jag * min(1, abs(dx) / 12): best = (dx, y - top, i)
    if best:
        dx, deep, i = best
        snow = deep < 46 + 9 * math.sin(dx * .4 + i)
        lightside = dx < 0
        c = ((.96, .98, 1) if lightside else (.76, .85, .95)) if snow else ((.50, .60, .74) if lightside else (.40, .50, .66))
        return mix(c, (.80, .89, .96), min(1, max(0, (y - 120) / 150)))
    glow = max(0, math.sin(x / W * math.tau * 2 + math.sin(y * .05) * .8)) * max(0, 1 - abs(y - 60) / 50)
    return mix(mix((.40, .58, .80), (.86, .93, .98), steps(y / 200, 14)), (.45, .95, .78), steps(glow, 6) * .45)
save("frost", frost)
