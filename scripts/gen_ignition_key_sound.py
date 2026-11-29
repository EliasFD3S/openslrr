"""Synthesizes the ignition key sound (#504): patch/sound/wav/engine/ignition_key.wav.

A steering-lock barrel turned by a key: the key's bit sliding in, then two
metallic detent clicks (accessory, then on), each a short noise burst through
a few damped resonances of a small steel part. Deterministic (fixed seed),
44.1 kHz mono 16-bit. Replace the file with a recording if you have one; the
host only needs the path.

    python scripts/gen_ignition_key_sound.py [output.wav]
"""

import math
import random
import struct
import sys
import wave

RATE = 44100


def click(out, start, gain, modes, length=0.045, noise_decay=0.0025):
    """A metal click: a noise burst exciting damped sine modes."""
    rng = random.Random(int(start * 1000) + 7)
    n = int(length * RATE)
    first = int(start * RATE)
    for i in range(n):
        t = i / RATE
        excite = rng.uniform(-1, 1) * math.exp(-t / noise_decay)
        ring = sum(a * math.exp(-t / d) * math.sin(2 * math.pi * f * t + p)
                   for f, a, d, p in modes)
        if first + i < len(out):
            out[first + i] += gain * (0.45 * excite + ring)


def slide(out, start, length, gain):
    """The key's bit rubbing past the pins: filtered, ticking noise."""
    rng = random.Random(3)
    first, n = int(start * RATE), int(length * RATE)
    low = 0.0
    for i in range(n):
        t = i / RATE
        envelope = math.sin(math.pi * t / length) ** 2
        ticks = 0.5 + 0.5 * (math.sin(2 * math.pi * 55 * t) > 0.8)
        low += 0.25 * (rng.uniform(-1, 1) - low)
        out[first + i] += gain * envelope * ticks * low


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "patch/sound/wav/engine/ignition_key.wav"
    out = [0.0] * int(0.42 * RATE)
    slide(out, 0.0, 0.09, 0.18)
    barrel = [(2950, 0.30, 0.010, 0.0), (4700, 0.22, 0.006, 1.0),
              (7300, 0.12, 0.004, 2.0), (1350, 0.10, 0.018, 0.5)]
    click(out, 0.10, 0.75, barrel)
    detent = [(3300, 0.30, 0.008, 0.3), (5200, 0.18, 0.005, 1.4),
              (1600, 0.12, 0.020, 2.2)]
    click(out, 0.23, 1.0, detent, length=0.06)
    peak = max(abs(s) for s in out) or 1
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", int(32767 * 0.8 * s / peak)) for s in out))


if __name__ == "__main__":
    main()
