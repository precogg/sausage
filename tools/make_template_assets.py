#!/usr/bin/env python3
"""Make hero.png and hero.mesh of the scaffolded game, in packages/cli/templates/game/assets/.

The mesh is a cube of one meter with rounded edges that stands on its origin. Its front, toward +z, shows the right half
of the picture and the other sides the left half. The format is described in packages/render/src/mesh.blood.
"""

import math
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "packages/cli/templates/game/assets"
SIZE = 32


def png(w: int, h: int, rgb: bytes) -> bytes:
    def chunk(name: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    rows = b"".join(b"\0" + rgb[y * w * 3 : (y + 1) * w * 3] for y in range(h))
    head = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")


def picture() -> bytes:
    out = bytearray()
    for y in range(SIZE):
        for x in range(SIZE * 2):
            u, front = x % SIZE, x >= SIZE
            c = (242, 120, 52) if y < 22 else (206, 84, 40)
            if front and 9 <= y < 17 and (7 <= u < 12 or 20 <= u < 25):
                c = (255, 255, 255) if y < 11 and u in (7, 8, 20, 21) else (40, 26, 34)
            if front and 19 <= y < 21 and 12 <= u < 20:
                c = (40, 26, 34)
            out += bytes(c)
    return bytes(out)


def mesh() -> bytes:
    half, bevel = 0.5, 0.1
    inner = half - bevel
    steps = [-half, -half + bevel * 0.4, -inner, inner, half - bevel * 0.4, half]
    # Right, up and out of each side; the front is the first.
    sides = [
        ((1, 0, 0), (0, 1, 0), (0, 0, 1)), ((-1, 0, 0), (0, 1, 0), (0, 0, -1)),
        ((0, 0, -1), (0, 1, 0), (1, 0, 0)), ((0, 0, 1), (0, 1, 0), (-1, 0, 0)),
        ((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((1, 0, 0), (0, 0, 1), (0, -1, 0)),
    ]
    vertices, indices = bytearray(), []
    n = len(steps)
    for side, (right, up, out) in enumerate(sides):
        first = side * n * n
        for b in steps:
            for a in steps:
                p = [right[i] * a + up[i] * b + out[i] * half for i in range(3)]
                core = [max(-inner, min(inner, x)) for x in p]
                away = [x - c for x, c in zip(p, core)]
                length = math.sqrt(sum(x * x for x in away))
                normal = [x / length for x in away]
                at = [c + x * bevel for c, x in zip(core, normal)]
                u = (a + half) / 2 + (0.5 if side == 0 else 0)
                v = half - b
                vertices += struct.pack("<3f3f2f2f4B4H", at[0], at[1] + half, at[2], *normal, u, v, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
        for y in range(n - 1):
            for x in range(n - 1):
                i = first + y * n + x
                indices += [i, i + 1, i + n + 1, i, i + n + 1, i + n]
    return struct.pack("<4sIIII", b"GSM2", len(vertices) // 52, len(indices), len(indices), 0) + vertices + struct.pack(f"<{len(indices)}I", *indices)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "hero.png").write_bytes(png(SIZE * 2, SIZE, picture()))
    (OUT / "hero.mesh").write_bytes(mesh())
