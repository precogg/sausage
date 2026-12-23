#!/usr/bin/env python3
"""Make the game's sounds in assets/. They stand in until someone records better ones: any .wav or .ogg by the same name."""
import math, random, struct
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "assets"
RATE = 24000


def save(name, seconds, f, gain=0.5):
    n = int(seconds * RATE)
    x = [f(i / RATE) for i in range(n)]
    top = max(abs(v) for v in x)
    # The last 5 ms fade, so that nothing clicks.
    data = b"".join(struct.pack("<h", round(v / top * gain * 32767 * min(1, (n - i) / 120))) for i, v in enumerate(x))
    head = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(data), b"WAVE", b"fmt ", 16, 1, 1, RATE, RATE * 2, 2, 16, b"data", len(data))
    (OUT / f"{name}.wav").write_bytes(head + data)


def noise(cut, seed):
    """Noise without what is above about `cut` Hz."""
    r, state, k = random.Random(seed), [0.0, 0.0], 1 - math.exp(-math.tau * cut / RATE)

    def f(_):
        state[0] += (r.uniform(-1, 1) - state[0]) * k
        state[1] += (state[0] - state[1]) * k
        return state[1]
    return f


def slide(a, b, t, length):
    """A sine that goes from a to b Hz."""
    return math.sin(math.tau * (a * t + (b - a) * t * t / (2 * length)))


thud, air = noise(500, 2), noise(1800, 3)
save("jump", 0.18, lambda t: slide(260, 720, t, 0.18) * (1 - t / 0.18), 0.3)
save("kick", 0.3, lambda t: (slide(190, 60, t, 0.3) + thud(t) * 3 * math.exp(-t * 60)) * math.exp(-t * 14), 0.7)
save("bonk", 0.45, lambda t: (slide(520, 130, t, 0.45) + 0.4 * slide(1240, 310, t, 0.45)) * math.exp(-t * 9) + thud(t) * 2 * math.exp(-t * 40), 0.6)
save("coin", 0.22, lambda t: math.sin(math.tau * (988 if t < 0.07 else 1319) * t) * math.exp(-t * 10), 0.25)
save("whistle", 0.5, lambda t: (math.sin(math.tau * 2300 * t + 9 * math.sin(math.tau * 28 * t)) + air(t)) * min(1, t * 60), 0.25)
save("horn", 1.6, lambda t: sum(math.tanh(3 * math.sin(math.tau * f * t)) for f in (174.6, 220, 261.6)) * min(1, t * 30) * min(1, (1.6 - t) * 3), 0.5)


# ---------- the music of each arena: loops that end where they begin

def hit(at, length, f):
    """f(t since `at`), and nothing before or long after. It wraps around the end of the loop."""
    return lambda t, whole: (lambda u: f(u) if u < length else 0)((t - at) % whole)


def song(name, whole, parts, gain=0.4):
    save(name, whole, lambda t: sum(p(t, whole) for p in parts), gain)


def kick(at, v=1.0): return hit(at, 0.35, lambda t: v * math.sin(math.tau * (46 * t + 14 * (1 - math.exp(-t * 26)) / 2.6)) * math.exp(-t * 11) * 1.3)
def clap(at, v=1.0):
    n = random.Random(at * 1000 + 5)
    return hit(at, 0.25, lambda t: v * n.uniform(-1, 1) * (math.exp(-t * 24) + (0.7 * math.exp(-(t - 0.013) * 60) if t > 0.013 else 0)) * 0.6)
def hat(at, v=0.2):
    n = random.Random(at * 1000 + 9)
    return hit(at, 0.06, lambda t: v * n.uniform(-1, 1) * math.exp(-t * 90))
def tone(at, length, f, v, wave="square"):
    shape = {"square": lambda x: math.tanh(2.5 * math.sin(math.tau * x)), "sine": lambda x: math.sin(math.tau * x) + 0.25 * math.sin(math.tau * 2.756 * x), "saw": lambda x: 2 * (x % 1) - 1}[wave]
    return hit(at, length, lambda t: v * shape(f * t) * min(1, t * 200) * math.exp(-t * 3.2 / length) * min(1, (length - t) * 60))


NOTE = {n: 440 * 2 ** ((i - 9) / 12) for i, n in enumerate("C C# D D# E F F# G G# A A# B".split())}
def f(name, octave): return NOTE[name] * 2.0 ** (octave - 4)

# Stomp, stomp, clap, and a bass that goes for a walk.
b = 60 / 112
song("venue/meadow", 8 * b, [x for bar in (0, 4) for x in (kick(bar * b), kick((bar + .5) * b, .8), clap((bar + 1) * b), kick((bar + 2) * b), kick((bar + 2.5) * b, .8), clap((bar + 3) * b))]
     + [tone(i * b, b * .8, f(n, 2), .33) for i, n in enumerate("C C G G A A F G".split())]
     + [tone((i + .5) * b, b * .4, f(n, 4), .12) for i, n in enumerate("E G D B C E A B".split())])
# Four to the floor, and an arpeggio over it.
b = 60 / 126
song("venue/neon", 8 * b, [kick(i * b) for i in range(8)] + [clap(i * b, .7) for i in (1, 3, 5, 7)] + [hat((i + .5) * b) for i in range(8)]
     + [tone(i * b / 4, b * .3, f("ACEA"[i % 4], 4 + (i % 4 == 3)) if i < 16 else f("FACF"[i % 4], 4 + (i % 4 == 3)), .13, "saw") for i in range(32)]
     + [tone((i + .5) * b, b * .45, f("A" if i < 4 else "F", 2), .4, "saw") for i in range(8)])
# Half as fast, with bells.
b = 60 / 92
song("venue/frost", 8 * b, [kick(0), kick(2.5 * b, .8), clap(2 * b, .8), kick(4 * b), kick(5.5 * b, .7), clap(6 * b, .8), hat(1 * b), hat(3 * b), hat(5 * b), hat(7 * b)]
     + [tone(i * b, b * 1.9, f(n, 5), .2, "sine") for i, n in enumerate("E B G D E C B G".split())]
     + [tone(i * b, b * 1.8, f(n, 2), .3) for i, n in ((0, "E"), (2, "E"), (4, "C"), (6, "D"))])
