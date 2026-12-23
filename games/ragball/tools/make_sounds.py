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


wind, thud, air = noise(900, 1), noise(500, 2), noise(1800, 3)
save("jump", 0.18, lambda t: slide(260, 720, t, 0.18) * (1 - t / 0.18), 0.3)
save("jet", 0.22, lambda t: wind(t) * math.sin(math.pi * t / 0.22), 0.35)
save("kick", 0.3, lambda t: (slide(190, 60, t, 0.3) + thud(t) * 3 * math.exp(-t * 60)) * math.exp(-t * 14), 0.7)
save("bonk", 0.45, lambda t: (slide(520, 130, t, 0.45) + 0.4 * slide(1240, 310, t, 0.45)) * math.exp(-t * 9) + thud(t) * 2 * math.exp(-t * 40), 0.6)
save("coin", 0.22, lambda t: math.sin(math.tau * (988 if t < 0.07 else 1319) * t) * math.exp(-t * 10), 0.25)
save("whistle", 0.5, lambda t: (math.sin(math.tau * 2300 * t + 9 * math.sin(math.tau * 28 * t)) + air(t)) * min(1, t * 60), 0.25)
save("horn", 1.6, lambda t: sum(math.tanh(3 * math.sin(math.tau * f * t)) for f in (174.6, 220, 261.6)) * min(1, t * 30) * min(1, (1.6 - t) * 3), 0.5)
