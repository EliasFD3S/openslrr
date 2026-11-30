"""Converts Elias's EngineSounds I4 samples (#532) for the patch: mono (their
two channels are identical), 44.1 kHz (the 22.05 kHz ones upsampled with a
polyphase filter), brightened, 16-bit, each levelled to an RMS of 0.25 (peaks
at most 0.98), into
patch/parts/engines/Einvagen_Duhen_Ishima_Focer/sounds/i4/<brand>/.

The recordings carry almost nothing above 3 kHz (under 0.5 % of their energy),
which Elias heard as muffled. An exciter rebuilds the treble: the band above
1.5 kHz is saturated, its new harmonics above 2.5 kHz are added back at 0.35
of the signal's level, and a high shelf lifts 3 kHz and up by 5 dB.

Usage: python scripts/convert_engine_sounds.py "<EngineSounds>/Engine/I4" <patch root>
"""
import os
import sys
import wave

import numpy as np
from scipy import signal

BRANDS = {
    "Duhen": ["Idle", "RevUp", "RevDown", "Exhaust", "Exhaust_Tuned"],
    "Einvagen": ["Idle", "RevUp", "RevDown", "Exhaust", "RevUp_Tuned", "RevDown_Tuned",
                 "Exhaust_Tuned"],
    "Ishima": ["Idle", "RevUp", "RevDown", "Exhaust", "RevUp_Tuned", "RevDown_Tuned",
               "Exhaust_Tuned"],
    "Shimutshibu": ["Idle", "RevUp", "RevDown", "Exhaust", "RevUp_Tuned", "RevDown_Tuned",
                    "Exhaust_Tuned"],
}


def find(folder, name):
    for f in os.listdir(folder):
        if f.lower() == name.lower() + ".wav":
            return os.path.join(folder, f)
    raise SystemExit(f"missing {name} in {folder}")


def high_shelf(x, rate, frequency, gain_db):
    # RBJ cookbook high shelf, slope 1.
    a = 10 ** (gain_db / 40)
    w = 2 * np.pi * frequency / rate
    alpha = np.sin(w) / 2 * np.sqrt(2)
    cos = np.cos(w)
    b = [a * ((a + 1) + (a - 1) * cos + 2 * np.sqrt(a) * alpha),
         -2 * a * ((a - 1) + (a + 1) * cos),
         a * ((a + 1) + (a - 1) * cos - 2 * np.sqrt(a) * alpha)]
    d = [(a + 1) - (a - 1) * cos + 2 * np.sqrt(a) * alpha,
         2 * ((a - 1) - (a + 1) * cos),
         (a + 1) - (a - 1) * cos - 2 * np.sqrt(a) * alpha]
    return signal.lfilter(np.array(b) / d[0], np.array(d) / d[0], x)


def brighten(x, rate):
    band = signal.sosfilt(signal.butter(2, 1500, "highpass", fs=rate, output="sos"), x)
    level = max(1e-6, float(np.sqrt((band * band).mean())))
    harmonics = np.tanh(band / level * 1.5)
    harmonics = signal.sosfilt(signal.butter(2, 2500, "highpass", fs=rate, output="sos"), harmonics)
    harmonics *= .35 * float(np.sqrt((x * x).mean())) / max(1e-6, float(np.sqrt((harmonics * harmonics).mean())))
    return high_shelf(x + harmonics, rate, 3000, 5)


def main(source, patch):
    for brand, names in BRANDS.items():
        out = os.path.join(patch, "parts", "engines", "Einvagen_Duhen_Ishima_Focer", "sounds",
                           "i4", brand.lower())
        os.makedirs(out, exist_ok=True)
        for name in names:
            w = wave.open(find(os.path.join(source, brand), brand + name))
            rate, channels, n = w.getframerate(), w.getnchannels(), w.getnframes()
            x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float32)
            x = x.reshape(-1, channels).mean(1) / 32768
            x -= x.mean()
            if rate < 44100:
                x = signal.resample_poly(x, 44100, rate)
                rate = 44100
            x = brighten(x, rate)
            x *= min(.25 / max(1e-6, float(np.sqrt((x * x).mean()))), .98 / max(1e-6, float(np.abs(x).max())))
            o = wave.open(os.path.join(out, name.lower() + ".wav"), "wb")
            o.setnchannels(1)
            o.setsampwidth(2)
            o.setframerate(rate)
            o.writeframes((x * 32767).astype("<i2").tobytes())
            o.close()
            print(brand, name, rate, round(n / rate, 2))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
