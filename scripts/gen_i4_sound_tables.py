"""Rewrites the seven I4 blocks' SfxTables (#538) from Mark's samples, for a
realistic engine: run after scripts/port_old_engine_sounds.py.

Usage: python scripts/gen_i4_sound_tables.py <patch root>

Mark's tables (#532) gave every loop a wide rpm range and volumes of 1 to 9
on FMOD's scale; the host clamps a gain to 1, so everything played at full
volume, and the off-load table held only the idle and the high loop. Here,
per brand set of Mark's samples (Idle, onverylow, onlow, onmid, onhigh):

- Pitch reference: each loop's firing frequency x 30 (an I4 fires twice a
  turn), measured from its spectrum (the harmonic comb's spacing), at the
  octave nearest Mark's own reference, which he set by ear.
- Table 0 (on load): the idle up to 1.8x its reference, then the four loops,
  each from 0.95x the previous reference to 1.3x its own (the last to the
  limiter), so a loop is never pitched far from its recording; the volume
  rises with the rpm and each loop's level is evened out (target RMS 0.45).
- Table 1 (off load): the idle, then the same loops at 0.45 of their on-load
  volume (an engine on the overrun is quieter and smoother, not another
  engine), and the turbo's blow-off from 3500 rpm.
- Turbo stages (Mark's getStage, slot 53 of the exhaust header): the
  whistle in table 0, rising with the rpm (0.05 to 0.35); the GTK
  supercharger's whine in both tables (off load at 0.3). As Mark did, a
  turbo's sounds need dynodata.P_turbo_waste > 0.
"""
import importlib.util
import os
import sys
import wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("port", os.path.join(HERE, "port_old_engine_sounds.py"))
port = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port)

PACK = "parts.engines.Einvagen_Duhen_Ishima_Focer"
SOUNDS = os.path.join("parts", "engines", "Einvagen_Duhen_Ishima_Focer", "sounds")
# Brand set: (folder, first id: Idle, onverylow, onlow, onmid, onhigh follow),
# Mark's references (onverylow, onlow, onmid, onhigh; idle 1000).
SETS = {
    "duhen": ("duhen", 0x14A, [2500, 4700, 6300, 7700]),
    "einvagen": ("Einvagen", 0x14F, [3000, 4100, 6500, 7400]),
    "ishima": ("Ishima", 0x154, [2500, 4700, 6300, 7400]),
    "focer": ("Focer", 0x159, [2500, 4700, 6300, 7400]),
}
BLOCKS = {
    "Duhen_D15V": "duhen", "Duhen_D18V": "duhen", "Duhen_D22V": "duhen",
    "Einvagen_110_GT": "einvagen", "Einvagen_PerPro_GTA": "einvagen",
    "Ishima_IshiBox": "ishima", "Shimutshibu_RC_B94S200": "focer",
}
# Mark's stages: (whistle id, blow-off id), the new ids of old 0x1506-0x1516.
TURBOS = {4: (0x15F, 0x15E), 6: (0x161, 0x162), 7: (0x163, 0x164), 8: (0x165, 0x166),
          9: (0x167, 0x168)}
SUPERCHARGER = (5, 0x160)
NAMES = ["Idle", "onverylow", "onlow", "onmid", "onhigh"]


def load(path):
    w = wave.open(path)
    x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float32) / 32768
    return x, w.getframerate()


def comb_spacing(x, rate):
    n = min(len(x), 2 ** 16)
    seg = x[(len(x) - n) // 2:(len(x) - n) // 2 + n]
    s = np.abs(np.fft.rfft(seg * np.hanning(n)))
    f = np.fft.rfftfreq(n, 1 / rate)
    best, best_score = 0.0, -1.0
    for f0 in np.arange(15, 400, .25):
        score = sum(np.interp(f0 * k, f, s) for k in range(1, 9)) / 8
        if score > best_score:
            best, best_score = f0, score
    return best


def reference(x, rate, mark):
    rpm = comb_spacing(x, rate) * 30
    candidates = [rpm * 2 ** k for k in range(-3, 4)]
    return min(candidates, key=lambda c: abs(np.log(c / mark)))


def find(folder, name):
    for f in os.listdir(folder):
        if os.path.splitext(f)[0].lower() == name.lower():
            return os.path.join(folder, f)
    raise SystemExit(f"{name} missing in {folder}")


def item(tab, sound, pitch, pmin, pmax, vmin, vmax, top=False):
    pmax_text = f"RPM_limit+{pmax:.0f}.0" if top else f"{pmax:.0f}.0"
    return (f"{tab}.addItem(new ResourceRef({PACK}:0x{sound:08X}r), {pitch:.0f}.0, {pmin:.0f}.0, "
            f"{pmax_text}, {vmin:.2f}, {vmax:.2f});")


def tables(patch, set_name):
    folder, first, mark = SETS[set_name]
    base = os.path.join(patch, SOUNDS, folder)
    refs, levels = [], []
    for k, name in enumerate(NAMES):
        x, rate = load(find(base, name))
        refs.append(reference(x, rate, 1000 if k == 0 else mark[k - 1]))
        levels.append(min(1.0, .45 / max(1e-3, float(np.sqrt((x * x).mean())))))
    idle = refs[0]
    on, off = [], []
    on.append(item("tab", first, idle, 0, idle * 1.8, .45 * levels[0], .5 * levels[0]))
    off.append(item("tab", first, idle, 0, idle * 1.9, .55 * levels[0], .4 * levels[0]))
    volumes = [(.45, .6), (.55, .75), (.7, .9), (.85, 1.0)]
    for k in range(1, 5):
        low = idle * 1.5 if k == 1 else refs[k - 1] * .95
        high = refs[k] * 1.3
        vmin, vmax = (v * levels[k] for v in volumes[k - 1])
        last = k == 4
        on.append(item("tab", first + k, refs[k], low, 1500 if last else high, vmin, vmax, last))
        off.append(item("tab", first + k, refs[k], low, 1500 if last else high, .45 * vmin,
                        .45 * vmax, last))
    return refs, on, off


def body(nl, set_name, refs, on, off):
    t3, t4 = "\t" * 3, "\t" * 4
    lines = [t3 + "// OpenSLRR #538: Mark's samples in tables built for a realistic engine",
             t3 + "// (scripts/gen_i4_sound_tables.py; loops' references "
             + ", ".join(f"{r:.0f}" for r in refs) + " rpm).",
             t3 + "getStage();", t3 + "SfxTable tab;",
             t3 + "if (tab = the_car.getSfxTable(0))", t3 + "{", t4 + "tab.clear();"]
    lines += [t4 + line for line in on]
    for stage, (whistle, _) in TURBOS.items():
        lines.append(t4 + f"if (stage == {stage} && dynodata.P_turbo_waste > 0)")
        lines.append(t4 + "\t" + item("tab", whistle, 5000, 2000, 1000, .05, .35, True))
    lines.append(t4 + f"if (stage == {SUPERCHARGER[0]})")
    lines.append(t4 + "\t" + item("tab", SUPERCHARGER[1], 5000, 800, 1000, .15, .4, True))
    lines += [t3 + "}", "", t3 + "if (tab = the_car.getSfxTable(1))", t3 + "{", t4 + "tab.clear();"]
    lines += [t4 + line for line in off]
    for stage, (_, bov) in TURBOS.items():
        lines.append(t4 + f"if (stage == {stage} && dynodata.P_turbo_waste > 0)")
        lines.append(t4 + "\t" + item("tab", bov, 5500, 3500, 1000, .8, .9, True))
    lines.append(t4 + f"if (stage == {SUPERCHARGER[0]})")
    lines.append(t4 + "\t" + item("tab", SUPERCHARGER[1], 5000, 800, 1000, .05, .12, True))
    lines += [t3 + "}", "", t3 + "if (tab = the_car.getSfxTable(2))", t3 + "{",
              t4 + "tab.clear();", t4 + "the_car.setSfxExhaustMinVol(0.9);", t3 + "}"]
    return nl + nl.join(lines) + nl + "\t\t"


def main(patch):
    src = os.path.join(patch, "parts", "engines", "Einvagen_Duhen_Ishima_Focer", "scripts", "src")
    built = {}
    for block, set_name in BLOCKS.items():
        if set_name not in built:
            built[set_name] = tables(patch, set_name)
        refs, on, off = built[set_name]
        path = os.path.join(src, f"{block}_block.java")
        text = open(path, encoding="latin1", newline="").read()
        nl = "\r\n" if "\r\n" in text else "\n"
        s, e = port.the_car_body(text)
        text = text[:s] + body(nl, set_name, refs, on, off) + text[e:]
        open(path, "w", encoding="latin1", newline="").write(text)
        print(block, set_name, [round(r) for r in refs])


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
