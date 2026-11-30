"""The I6 and V8 blocks' engine sounds (#538) from Elias's EngineSounds samples.

Usage:
  python scripts/gen_i6_v8_sound_tables.py convert "<EngineSounds>/Engine" <patch root>
  python scripts/build_patch_rpks.py <stock game> <patch root>
  python scripts/gen_i6_v8_sound_tables.py tables <stock sources> <patch root>

`convert` makes each brand's loops mono, at their own rate, levelled to an
RMS of 0.25 (no other processing: Elias preferred the plain samples), into
patch/parts/engines/<pack>/sounds/es/<brand>/, and lists them in
es_engine_sounds.txt for build_patch_rpks.py (the pack's sound folder 0x5).

`tables` writes each block's SfxTables (its stock source, or its patch where
one exists), reading the sounds' ids from the patched RPK:
- Pitch reference: the loop's firing frequency (the spectrum's harmonic
  comb) x 20 for an I6 (three firings a turn) or x 15 for a V8 (four), at the
  octave nearest a typical value (idle 850 rpm, rev loops 4000 on an I6 and
  3500 on a V8, exhaust 3000).
- Table 0 (on load): the idle up to 1.8x its reference, fading out, and the
  RevUp loop from 1.5x the idle reference to the limiter, fading in, its
  volume rising with the rpm.
- Table 1 (off load): the idle, and the RevDown loop (Prime: RevDownLow
  below the middle of the range, RevDown above), quieter.
- Table 2: the exhaust loop, louder with the throttle (host).
- A brand's _Tuned loops play on a prepped engine (addItemLoad variant 2),
  its stock ones otherwise (variant 1).
"""
import os
import re
import struct
import sys
import wave

import numpy as np

BRANDS = {
    # brand: (pack, cylinders, folder in EngineSounds/Engine)
    "baiern": ("Baiern_Emer", 6, "I6/Baiern"),
    "emer": ("Baiern_Emer", 6, "I6/Emer"),
    "mc": ("MC_Prime_SuperDuty", 8, "V8/MC"),
    "prime": ("MC_Prime_SuperDuty", 8, "V8/Prime"),
    "superduty": ("MC_Prime_SuperDuty", 8, "V8/Superduty"),
}
LOOPS = ["Idle", "RevUp", "RevDown", "RevDownLow", "Exhaust",
         "Idle_Tuned", "RevUp_Tuned", "RevDown_Tuned", "Exhaust_Tuned"]
BLOCKS = {
    "Baiern_Devils_6SFi_3_6": "baiern", "Baiern_Kraftwerk_2_5": "baiern",
    "Emer_MotorSport_GT2": "emer", "Emer_StreetGT": "emer",
    "MC": "mc", "MC_Prime_SuperDuty_104er_engine": "prime", "SuperDuty_5_4": "superduty",
}
HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "es_engine_sounds.txt")


def sound_dir(patch, pack, brand):
    return os.path.join(patch, "parts", "engines", pack, "sounds", "es", brand)


def find(folder, stem):
    for f in os.listdir(folder):
        if os.path.splitext(f)[0].lower() == stem.lower():
            return os.path.join(folder, f)
    return None


def convert(source, patch):
    lines = ["# OpenSLRR #538: EngineSounds I6/V8 loops; pack, alias, sourcefile."]
    for brand, (pack, _, folder) in BRANDS.items():
        src = os.path.join(source, folder)
        title = os.path.basename(folder)
        out = sound_dir(patch, pack, brand)
        os.makedirs(out, exist_ok=True)
        for loop in LOOPS:
            path = find(src, title + loop)
            if not path:
                continue
            w = wave.open(path)
            rate, channels, n = w.getframerate(), w.getnchannels(), w.getnframes()
            x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float32)
            x = x.reshape(-1, channels).mean(1) / 32768
            x -= x.mean()
            x *= min(.25 / max(1e-6, float(np.sqrt((x * x).mean()))), .98 / max(1e-6, float(np.abs(x).max())))
            name = loop.lower() + ".wav"
            o = wave.open(os.path.join(out, name), "wb")
            o.setnchannels(1)
            o.setsampwidth(2)
            o.setframerate(rate)
            o.writeframes((x * 32767).astype("<i2").tobytes())
            o.close()
            rel = f"parts\\engines\\{pack}\\sounds\\es\\{brand}\\{name}"
            lines.append(f"{pack} es_{brand}_{loop.lower()} {rel}")
            print(brand, loop, rate, round(n / rate, 2))
    open(LIST, "w", newline="\n").write("\n".join(lines) + "\n")


def rpk_ids(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, {}
    for _ in range(count):
        sup, tid, ty, fl, f, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        out[b[off + 23:off + 23 + al].split(b"\0")[0].decode("latin1")] = tid & 0xFFFF
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def comb(x, rate):
    n = min(len(x), 2 ** 16)
    seg = x[(len(x) - n) // 2:(len(x) - n) // 2 + n]
    s = np.abs(np.fft.rfft(seg * np.hanning(n)))
    f = np.fft.rfftfreq(n, 1 / rate)
    best, score = 0.0, -1.0
    for f0 in np.arange(15, 500, .25):
        v = sum(np.interp(f0 * k, f, s) for k in range(1, 9)) / 8
        if v > score:
            best, score = f0, v
    return best


def reference(path, factor, typical):
    w = wave.open(path)
    x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float32) / 32768
    rpm = comb(x, w.getframerate()) * factor
    return min((rpm * 2 ** k for k in range(-3, 4)), key=lambda c: abs(np.log(c / typical)))


def the_car_body(text):
    start = text.index("public void updatevariables()")
    open_at = text.index("if (the_car)", start)
    brace = text.index("{", open_at)
    depth, i = 0, brace
    while True:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return brace + 1, i
        i += 1


def tables(sources, patch):
    for block, brand in BLOCKS.items():
        pack, cylinders, _ = BRANDS[brand]
        ids = rpk_ids(os.path.join(patch, "parts", "engines", pack + ".rpk"))
        folder = sound_dir(patch, pack, brand)
        have = {os.path.splitext(f)[0] for f in os.listdir(folder)}
        factor = 20 if cylinders == 6 else 15
        rev_typical = 4000 if cylinders == 6 else 3500
        typical = {"idle": 850, "revup": rev_typical, "revdown": rev_typical, "revdownlow": 2000,
                   "exhaust": 3000}

        def ref(loop):
            return reference(os.path.join(folder, loop + ".wav"), factor,
                             typical[loop.replace("_tuned", "")])

        def add(table, loop, pmin, pmax, vmin, vmax, tuned_pair, top=False):
            variant = 0
            if tuned_pair:
                variant = 2 if loop.endswith("_tuned") else 1
            pitch = ref(loop)
            sound = ids[f"es_{brand}_{loop}"]
            high = f"RPM_limit+{pmax:.0f}.0" if top else f"{pmax:.0f}.0"
            return (f"{table}.addItemLoad(new ResourceRef(parts.engines.{pack}:0x{sound:08X}r), "
                    f"{pitch:.0f}.0, {pmin:.0f}.0, {high}, {vmin:.2f}, {vmax:.2f}, 0.0, 1.0, {variant});")

        idle = ref("idle")
        lines = ["// OpenSLRR #538: EngineSounds loops (scripts/gen_i6_v8_sound_tables.py).",
                 "SfxTable tab;", "if (tab = the_car.getSfxTable(0))", "{", "\ttab.clear();"]
        for loop in ("idle", "idle_tuned"):
            if loop in have:
                lines.append("\t" + add("tab", loop, 0, idle * 1.8, .5, .12, "idle_tuned" in have))
        for loop in ("revup", "revup_tuned"):
            if loop in have:
                lines.append("\t" + add("tab", loop, idle * 1.2, 1000, .25, .95, "revup_tuned" in have,
                                        True))
        lines += ["}", "", "if (tab = the_car.getSfxTable(1))", "{", "\ttab.clear();"]
        for loop in ("idle", "idle_tuned"):
            if loop in have:
                lines.append("\t" + add("tab", loop, 0, idle * 1.9, .55, .15, "idle_tuned" in have))
        if "revdownlow" in have:
            middle = (idle * 1.2 + 4500) / 2
            lines.append("\t" + add("tab", "revdownlow", idle * 1.2, middle, .2, .4, False))
            lines.append("\t" + add("tab", "revdown", middle * .9, 1000, .35, .6, False, True))
        else:
            for loop in ("revdown", "revdown_tuned"):
                if loop in have:
                    lines.append("\t" + add("tab", loop, idle * 1.2, 1000, .2, .6,
                                            "revdown_tuned" in have, True))
        lines += ["}", "", "if (tab = the_car.getSfxTable(2))", "{", "\ttab.clear();"]
        for loop in ("exhaust", "exhaust_tuned"):
            if loop in have:
                lines.append("\t" + add("tab", loop, 600, 1000, .35, .8, "exhaust_tuned" in have, True))
        lines += ["\tthe_car.setSfxExhaustMinVol(0.5);", "}"]
        src_rel = os.path.join("parts", "engines", pack, "scripts", "src", f"{block}_block.java")
        target = os.path.join(patch, src_rel)
        base = target if os.path.exists(target) else os.path.join(sources, src_rel)
        text = open(base, encoding="latin1", newline="").read()
        nl = "\r\n" if "\r\n" in text else "\n"
        s, e = the_car_body(text)
        # Keep the body's other settings (the Devils block sets the starter
        # torque there; without it the car will not start).
        kept = [line.strip() for line in text[s:e].splitlines()
                if re.match(r"\s*the_car\.\w+\s*=(?!=)", line)]
        if kept:
            lines[1:1] = kept + [""]
        body = nl + nl.join(("\t\t\t" + line) if line else "" for line in lines) + nl + "\t\t"
        os.makedirs(os.path.dirname(target), exist_ok=True)
        open(target, "w", encoding="latin1", newline="").write(text[:s] + body + text[e:])
        print(block, brand, "idle", round(idle))


if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] not in ("convert", "tables"):
        raise SystemExit(__doc__)
    (convert if sys.argv[1] == "convert" else tables)(sys.argv[2], sys.argv[3])
