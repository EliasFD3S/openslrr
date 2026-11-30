"""Converts Elias's EngineSounds I4 samples (#532) for the patch: mono (their
two channels are identical), at their own sample rate, 16-bit, each levelled
to an RMS of 0.25 (peaks at most 0.98), into
patch/parts/engines/Einvagen_Duhen_Ishima_Focer/sounds/i4/<brand>/.

An upsampling to 44.1 kHz with an exciter and a treble shelf was tried for
their dark recordings; Elias preferred the plain samples.

Usage: python scripts/convert_engine_sounds.py "<EngineSounds>/Engine/I4" <patch root>
"""
import os
import sys
import wave

import numpy as np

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
