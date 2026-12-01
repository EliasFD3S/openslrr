"""Ports Mark's I4 engine and turbo sounds (#532) from Elias's old install:
the SfxTables of its seven I4 blocks (made with FMOD at the time) and the
sounds they name.

Usage: python scripts/port_old_engine_sounds.py <old install> <stock sources> <patch root>

- Sounds: every sound the old blocks name for the engines (old ids
  0x1000-0x1019: the Duhen, Einvagen, Ishima and Focer folders) and for the
  stock turbochargers of the game (0x1506-0x1516), made mono (the engine
  voices are placed in 3D) at their own rate and length, into the patch at
  their old paths. The mod turbos the old blocks also name (diesel WR*,
  turbocharger_1-6, twin) are not in the game and are left out.
- Their RPK entries follow the RC-S6R's in the patched
  Einvagen_Duhen_Ishima_Focer.rpk, in OLD_SOUNDS order (build_patch_rpks.py
  reads old_engine_sounds.txt), so the new id of the n-th is 0x14A + n.
- Blocks: each block is its stock source (the B94S200 its #526 patch) with the
  old block's `stage` field, its getStage() (the turbo on the exhaust
  header's slot 53, minus the mod turbos) and the body of its `if (the_car)`
  in updatevariables (the SfxTables per stage), the sound ids renumbered and
  the lines naming a left-out sound removed.
"""
import os
import re
import struct
import subprocess
import sys
import wave

import numpy as np

BLOCKS = ["Duhen_D15V", "Duhen_D18V", "Duhen_D22V", "Einvagen_110_GT",
          "Einvagen_PerPro_GTA", "Ishima_IshiBox", "Shimutshibu_RC_B94S200"]
MOD_TURBOS = ["diesel_WRA_turbocharger", "diesel_WRB_turbocharger", "diesel_WRZ_turbocharger",
              "turbocharger_1", "turbocharger_2", "turbocharger_3", "turbocharger_4",
              "turbocharger_5", "turbocharger_6", "turbocharger_twin"]
ENGINE_IDS = [i for i in range(0x1000, 0x101A) if (i & 0xF) <= 9]
TURBO_IDS = list(range(0x1506, 0x150A)) + list(range(0x1510, 0x1517))
FIRST_NEW_ID = 0x14A
PACK = "parts.engines.Einvagen_Duhen_Ishima_Focer"
ENGINES = os.path.join("parts", "engines", "Einvagen_Duhen_Ishima_Focer")


def rpk_sources(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    size, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, {}
    for _ in range(count):
        sup, tid, ty, fl, f, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        payload = b[o:o + sz].decode("latin1")
        m = re.search(r"sourcefile (\S+)", payload)
        if m:
            out[tid & 0xFFFF] = m.group(1)
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def convert(source, target):
    w = wave.open(source)
    rate, channels, n = w.getframerate(), w.getnchannels(), w.getnframes()
    x = np.frombuffer(w.readframes(n), dtype="<i2").reshape(-1, channels).astype(np.int32)
    mono = x.mean(1).astype("<i2")
    os.makedirs(os.path.dirname(target), exist_ok=True)
    o = wave.open(target, "wb")
    o.setnchannels(1)
    o.setsampwidth(2)
    o.setframerate(rate)
    o.writeframes(mono.tobytes())
    o.close()


def method(text, header):
    start = text.index(header)
    depth, i = 0, text.index("{", start)
    while True:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return start, i + 1
        i += 1


def the_car_body(text):
    start, end = method(text, "public void updatevariables()")
    block = text[start:end]
    open_at = block.index("if (the_car)")
    brace = block.index("{", open_at)
    depth, i = 0, brace
    while True:
        depth += {"{": 1, "}": -1}.get(block[i], 0)
        if depth == 0:
            return start + brace + 1, start + i
        i += 1


def main(old, sources, patch):
    sources_by_id = rpk_sources(os.path.join(old, ENGINES + ".rpk"))
    keep = ENGINE_IDS + TURBO_IDS
    new_id, entries = {}, []
    for n, old_id in enumerate(keep):
        rel = sources_by_id[old_id]
        new_id[old_id] = FIRST_NEW_ID + n
        convert(os.path.join(old, rel.replace("\\", os.sep)), os.path.join(patch, rel.replace("\\", os.sep)))
        entries.append(rel)
    with open(os.path.join(os.path.dirname(__file__), "old_engine_sounds.txt"), "w", newline="\n") as f:
        f.write("# OpenSLRR #532: Mark's I4 engine and turbo sounds, in id order from 0x14A.\n")
        for old_id, rel in zip(keep, entries):
            f.write(f"{old_id:04x} {rel}\n")
    src_dir = os.path.join(ENGINES, "scripts", "src")
    for block in BLOCKS:
        name = f"{block}_block.java"
        if block == "Shimutshibu_RC_B94S200":
            git = ["git", "show", "origin/main:patch/" + src_dir.replace(os.sep, "/") + "/" + name]
            ours = subprocess.run(git, capture_output=True, check=True).stdout.decode("latin1")
        else:
            ours = open(os.path.join(sources, src_dir, name), encoding="latin1", newline="").read()
        theirs = open(os.path.join(old, src_dir, name), encoding="latin1", newline="").read()
        nl = "\r\n" if "\r\n" in ours else "\n"
        # getStage without the mod turbos.
        s, e = method(theirs, "protected void getStage()")
        stage = theirs[s:e]
        for cls in MOD_TURBOS:
            stage = re.sub(r"if\(exhaust\.partOnSlot\(53\) instanceof " + cls +
                           r"\)\s*\{\s*stage = \d+;\s*\}\s*else\s*", "", stage)
        if any(cls + ")" in stage for cls in MOD_TURBOS):
            raise SystemExit(f"{name}: a mod turbo is left in getStage")
        # The SfxTables, renumbered.
        s, e = the_car_body(theirs)
        body = theirs[s:e]
        lines = []
        for line in re.split(r"\r?\n", body):
            ids = [int(h, 16) for h in re.findall(PACK.replace(".", r"\.") + r":0x([0-9A-Fa-f]+)r", line)]
            if any(i not in new_id for i in ids):
                # A left-out mod turbo's sound, and the brace-less `if` that
                # guarded it.
                if lines and lines[-1].strip().startswith("if") and lines[-1].strip().endswith(")"):
                    lines.pop()
                continue
            for i in ids:
                line = re.sub(PACK.replace(".", r"\.") + f":0x{i:08X}r", f"{PACK}:0x{new_id[i]:08X}r",
                              line, flags=re.I)
            lines.append(line)
        body = (nl + "\t\t\t// OpenSLRR #532: Mark's SfxTables from Elias's old install, per turbo"
                + nl + "\t\t\t// stage (getStage); the mod turbos' sounds left out." + nl
                + nl.join(lines).lstrip("\r\n"))
        s, e = the_car_body(ours)
        ours = ours[:s] + body + ours[e:]
        # The stage field and getStage before updatevariables.
        head = ours.index("\tpublic void updatevariables()")
        stage = stage.replace("\r\n", "\n").replace("\n", nl)
        insert = ("\t// OpenSLRR #532: the turbo stage of Mark's SfxTables (old install)." + nl +
                  "\tpublic int stage;" + nl + nl + "\t" + stage + nl + nl)
        ours = ours[:head] + insert + ours[head:]
        open(os.path.join(patch, src_dir, name), "w", encoding="latin1", newline="").write(ours)
        print(name, len(lines), "lines")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
