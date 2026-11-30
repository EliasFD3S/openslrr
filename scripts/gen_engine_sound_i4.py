"""Writes EngineSound_I4.java (#532) into the patch."""
import sys

out = sys.argv[1]
BASE = 0x14A
# (brand, [(name, reference rpm)]) in build_patch_rpks.py's order.
BRANDS = [
    # Reference rpm: each loop's firing frequency x 30 (an I4 fires twice a
    # turn). The measure is ambiguous by an octave on these loops; the lower
    # octave is taken where the spectrum peaks there, and for the loops that
    # measured above 5000 rpm, so a loop is pitched up rather than down
    # (Elias heard the first, higher picks as muffled). Tune by ear here.
    ("DUHEN", [("idle", 820), ("revup", 1938), ("revdown", 2859), ("exhaust", 3000),
               ("exhaust_tuned", 4513)]),
    ("EINVAGEN", [("idle", 736), ("revup", 2730), ("revdown", 2724), ("exhaust", 3008),
                  ("revup_tuned", 2716), ("revdown_tuned", 2029), ("exhaust_tuned", 3492)]),
    ("ISHIMA", [("idle", 750), ("revup", 3981), ("revdown", 3981), ("exhaust", 2029),
                ("revup_tuned", 3008), ("revdown_tuned", 3014), ("exhaust_tuned", 2705)]),
    ("SHIMUTSHIBU", [("idle", 1148), ("revup", 3714), ("revdown", 3714), ("exhaust", 3278),
                     ("revup_tuned", 4901), ("revdown_tuned", 3274), ("exhaust_tuned", 4360)]),
]

ids = {}
next_id = BASE
for brand, names in BRANDS:
    for name, rpm in names:
        ids[(brand, name)] = (next_id, rpm)
        next_id += 1


def ref(brand, name):
    i, _ = ids[(brand, name)]
    return f"new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x{i:08X}r)"


def rpm(brand, name):
    return f"{ids[(brand, name)][1]}.0"


lines = []
w = lines.append
w("package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;")
w("")
w("import java.util.*;")
w("import java.util.resource.*;")
w("import java.game.*;")
w("import java.game.parts.*;")
w("import java.game.cars.*;")
w("import java.game.parts.bodypart.*;")
w("")
w("// OpenSLRR #532: the stock I4 blocks' engine sounds, from Elias's EngineSounds")
w("// samples (parts/engines/Einvagen_Duhen_Ishima_Focer/sounds/i4, the patched")
w("// Einvagen_Duhen_Ishima_Focer.rpk 0x14A-0x163). Table 1 holds the idle loop,")
w("// fading out by 2600 rpm; table 0 the rev loops from 1800 rpm, RevUp under")
w("// load (throttle 0.25 and up) and RevDown off it (0.2 and below); table 2 the")
w("// exhaust, louder with the throttle, with a little reverb. A brand's _Tuned")
w("// loops play on a prepped engine (variant 2), its stock ones otherwise")
w("// (variant 1). Each loop's pitch reference is the rpm it was recorded at.")
w("public class EngineSound_I4")
w("{")
for k, (brand, _) in enumerate(BRANDS):
    w(f"\tfinal static int {brand} = {k};")
w("")
w("\tpublic static void set( Chassis car, int brand )")
w("\t{")
w("\t\tif (!car)")
w("\t\t\treturn;")
w("\t\tSfxTable rev = car.getSfxTable(0);")
w("\t\tSfxTable idle = car.getSfxTable(1);")
w("\t\tSfxTable exhaust = car.getSfxTable(2);")
w("\t\tif (!rev || !idle || !exhaust)")
w("\t\t\treturn;")
w("\t\trev.clear();")
w("\t\tidle.clear();")
w("\t\texhaust.clear();")
for k, (brand, names) in enumerate(BRANDS):
    have = {n for n, _ in names}
    rev_tuned = "revup_tuned" in have
    w(f"\t\t{'if' if k == 0 else 'else if'} (brand == {brand})")
    w("\t\t{")
    w(f"\t\t\tidle.addItem( {ref(brand, 'idle')}, {rpm(brand, 'idle')}, 0.0, 2600.0, 0.60, 0.0 );")
    stock_variant = 1 if rev_tuned else 0
    w(f"\t\t\trev.addItemLoad( {ref(brand, 'revup')}, {rpm(brand, 'revup')}, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, {stock_variant} );")
    w(f"\t\t\trev.addItemLoad( {ref(brand, 'revdown')}, {rpm(brand, 'revdown')}, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, {stock_variant} );")
    if rev_tuned:
        w(f"\t\t\trev.addItemLoad( {ref(brand, 'revup_tuned')}, {rpm(brand, 'revup_tuned')}, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 2 );")
        w(f"\t\t\trev.addItemLoad( {ref(brand, 'revdown_tuned')}, {rpm(brand, 'revdown_tuned')}, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 2 );")
    w(f"\t\t\texhaust.addItemLoad( {ref(brand, 'exhaust')}, {rpm(brand, 'exhaust')}, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 1 );")
    w(f"\t\t\texhaust.addItemLoad( {ref(brand, 'exhaust_tuned')}, {rpm(brand, 'exhaust_tuned')}, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 2 );")
    w("\t\t}")
w("\t\texhaust.setReverb( 0.12, 0.35 );")
w("\t\tcar.setSfxExhaustMinVol( 0.6 );")
w("\t}")
w("}")
open(out, "w", newline="").write("\r\n".join(lines) + "\r\n")
print(next_id - 1)
