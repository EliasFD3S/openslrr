"""Adjustable race suspension (#551): fully adjustable running gear for the
race versions (Baiern CoupeSport GT III, Duhen Racing SunStrip 2.0 CDVC,
Shimutshibu Focer WRC, Emer MotorSport Nonus GT II).

Usage:
  python scripts/gen_race_suspension.py sources <stock sources> <patch root> <stock game>
  python scripts/build_patch_rpks.py <stock game> <patch root>
  python scripts/gen_race_suspension.py cars <patch root>
  then compile parts\\running_gear\\scripts\\{FL,FR,RL,RR}_susp, shocks,
  springs and sways, the four cars' scripts and parts\\scripts\\rgkits.

Each adjustable part is a subclass of the car's own part (`<class>_adj`,
same CFG, same catalog category), so a saved car with the stock parts loads
as before; the subclass alone saves its settings (its own versioned block
after its parent's):
- suspensions: camber and toe per corner, and caster on the front struts
  (the top mount moved fore and aft, as camber plates do);
- shock absorbers: bound damping, slow rebound (the rebound factor below the
  valve's knee) and fast rebound (the slope past it, WheelRef.setDampingCurve);
- springs: ride height (the spring's rest length, within its travel);
- anti-roll bars: stiffness, 0 (disconnected) to twice the factory bar.
`sources` writes the Java sources and the RPK list (race_suspension_rpk.txt,
in parts.rpk); `cars` points the four cars' stock parts lists and their
running gear kits (#545) at the adjustable parts.
"""
import glob
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "race_suspension_rpk.txt")
BS = "\\"
CARS = {  # part prefix: (car class source under patch/cars/racers, kit class)
    "Baiern_GT": ("Baiern_data", "Baiern_CoupeSport_GT_III"),
    "SunStrip_20": ("Duhen_data", "Duhen_Racing_SunStrip_2_0_CDVC"),
    "Focer_WRC": ("Focer_data", "Shimutshibu_Focer_WRC"),
    "Nonus_GT2": ("Nonus_data", "Emer_MotorSport_Nonus_GT_II"),
}
# kind: (folder under parts/running_gear/scripts, package, class name pattern)
KINDS = [
    ("strut", "FL_susp", "fl_susp", "{p}_FL_McPherson_strut"),
    ("strut", "FR_susp", "fr_susp", "{p}_FR_McPherson_strut"),
    ("arm", "RL_susp", "rl_susp", "{p}_RL_trailing_arm"),
    ("arm", "RR_susp", "rr_susp", "{p}_RR_trailing_arm"),
    ("shock", "shocks", "shocks", "shock_absorber_{p}_front"),
    ("shock", "shocks", "shocks", "shock_absorber_{p}_rear"),
    ("spring", "springs", "springs", "spring_{p}_front"),
    ("spring", "springs", "springs", "spring_{p}_rear"),
    ("sway", "sways", "sways", "swaybar_{p}_front"),
    ("sway", "sways", "sways", "swaybar_{p}_rear"),
]


def rpk_entries(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, []
    for _ in range(count):
        sup, tid, ty, fl, _, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        out.append(dict(id=tid & 0xFFFF, sup=sup, ty=ty, text=b[o:o + sz].decode("latin1")))
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def base_source(patch, sources, folder, cls):
    for root in (os.path.join(patch, "parts", "running_gear", "scripts"),
                 os.path.join(sources, "parts", "running_gear", "scripts")):
        for sub in (folder, folder.lower()):
            p = os.path.join(root, sub, "src", cls + ".java")
            if os.path.exists(p):
                return open(p, encoding="latin1").read()
    raise SystemExit(f"no source for {cls}")


def imports(text):
    return "".join(line + "\n" for line in text.splitlines() if line.startswith("import "))


TUNING = """
	// Reset (#551): the slider and its value label (setValue leaves the label).
	public void resetSlider( Event m, int cmd, float v, String label )
	{{
		Gadget g = m.gadget.osd.findGadget( this, cmd );
		if (g)
		{{
			g.setValue( v );
			((Slider)g).changeVLabelText( label );
		}}
	}}

	public int isTuneable()
	{{
		return 1;
	}}

	public void endTuningSession( int cancelled )
	{{
		if( cancelled )
		{{
{restore}
		}}
		else
		{{
			GameLogic.spendTime(5*60);
			getCar_LocalVersion();
			if (the_car)
				the_car.forceUpdate();
		}}
	}}
"""


def strut_source(pkg, cls, base, text, front):
    hub = re.search(r"wheel\.setHub\(\s*([^;]*)\);", text, re.S)
    args = [a.strip() for a in hub.group(1).split(",")] if hub else []
    caster_code = ""
    if front and len(args) == 10:
        l, p1x, p1y, p1z, p2x, p2y, p2z, pcx, pcy, pcz = args
        caster_code = f"""
		// A strut's camber and caster come from its top mount: the fit lays
		// the hub along the strut, so the offsets move the top mount (camber
		// plates), inboard for negative camber, rearward for more caster.
		if ((caster != 0.0 || camber != factory_camber) && the_car)
		{{
			WheelRef wheel = the_car.getWheel(getWheelID());
			if (wheel)
			{{
				float tc = Math.tan(caster*DEG2RAD);
				// 0.84: the lower joint stands above the hub point the strut's
				// height is measured from (measured: 4 deg asked gave 4.75).
				float tx = -0.84*side*Math.tan((camber - factory_camber)*DEG2RAD);
				wheel.setHub( {l},
				              {p1x}, {p1y}, {p1z},
				              {p2x}, {p2y}, {p2z},
				              {pcx} + ({pcy} - ({p1y}))*tx, {pcy}, {pcz} + ({pcy} - ({p1y}))*tc );
			}}
		}}"""
    caster_menu = ('\t\tm.addItem( "Caster", 3, caster, -2.0, 3.0, 21, null ).changeVLabelText('
                   'Float.toString(caster, "   %1.2f deg"));\n') if caster_code else ""
    caster_msg = """		else
		if( m.cmd == 3 )
		{
			caster = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(caster, "   %1.2f deg"));
		}
""" if caster_code else ""
    tuning = TUNING.format(restore="\t\t\tcamber = old_camber;\n\t\t\ttoe = old_toe;\n\t\t\tcaster = old_caster;")
    caster_reset = "			resetSlider( m, 3, caster, Float.toString(caster, \"   %1.2f deg\") );" if caster_code else ""
    what = ", and caster (the top mount moved fore and aft)" if caster_code else ""
    if caster_code:
        # A strut's camber comes from its top mount alone: setYpr keeps the
        # factory camber, which the fit would otherwise partly fight.
        update_body = ("\t\tfloat tuned = camber;\n\t\tcamber = factory_camber;\n"
                       "\t\tsuper.updatevariables();\n\t\tcamber = tuned;" + caster_code)
    else:
        update_body = "\t\tsuper.updatevariables();"
    return f"""package java.game.parts.running_gear.{pkg};

{imports(text)}import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// {base}: camber and toe{what}.
public class {cls} extends {base}
{{
	float	factory_camber, factory_toe;
	float	caster = 0.0;	// degrees added to the factory caster
	float	old_camber, old_toe, old_caster;

	public {cls}( int id )
	{{
		super( id );
		name = name + " (adjustable)";
		value = value * 1.6;
		factory_camber = camber;
		factory_toe = toe;
	}}

	public void updatevariables()
	{{
{update_body}
	}}

	public void save( File saveGame )
	{{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( camber );
		saveGame.write( toe );
		saveGame.write( caster );
	}}

	public void load( File saveGame )
	{{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
		{{
			camber = saveGame.readFloat();
			toe = saveGame.readFloat();
			caster = saveGame.readFloat();
		}}
	}}

	public void buildTuningMenu( Menu m )
	{{
		old_camber = camber;
		old_toe = toe;
		old_caster = caster;
		m.addItem( "Camber", 1, camber, -5.0, 1.0, 61, null ).changeVLabelText( Float.toString(camber, "   %1.1f deg"));
		m.addItem( "Toe (in +)", 2, toe, -0.5, 0.5, 41, null ).changeVLabelText( Float.toString(toe, "   %1.2f deg"));
{caster_menu}		m.addItem( "Reset to factory defaults", 0 );
	}}
{tuning}
	public void handleMessage( Event m )
	{{
		if( m.cmd == 0 )
		{{
			camber = factory_camber;
			toe = factory_toe;
			caster = 0.0;
			resetSlider( m, 1, camber, Float.toString(camber, "   %1.1f deg") );
			resetSlider( m, 2, toe, Float.toString(toe, "   %1.2f deg") );
{caster_reset}
		}}
		else
		if( m.cmd == 1 )
		{{
			camber = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(camber, "   %1.1f deg"));
		}}
		else
		if( m.cmd == 2 )
		{{
			toe = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(toe, "   %1.2f deg"));
		}}
{caster_msg}	}}
}}
"""


def shock_source(pkg, cls, base, text):
    return f"""package java.game.parts.running_gear.{pkg};

{imports(text)}import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// {base}: bound damping, slow rebound (the rebound factor below the valve's
// knee) and fast rebound (the slope past the knee, WheelRef.setDampingCurve).
public class {cls} extends {base}
{{
	float	fast_rebound = 0.55;	// share of the slow rebound slope past the knee
	float	old_fast_rebound;

	public {cls}( int id )
	{{
		super( id );
		min_damping = damping * 0.5;
		max_damping = damping * 2.0;
		rebound_factor_interval = 0.6;
		calcStuffs();
		default_damping = damping;
		default_rebound_factor = rebound_factor;
		name = name + " (adjustable)";
		value = value * 1.8;
	}}

	public void updatevariables()
	{{
		super.updatevariables();
		WheelRef whl = getWheel();
		if (whl)
			whl.setDampingCurve( 0.10, 0.45, 0.13, fast_rebound );
	}}

	public void save( File saveGame )
	{{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( fast_rebound );
	}}

	public void load( File saveGame )
	{{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			fast_rebound = saveGame.readFloat();
	}}

	// Reset (#551): the slider and its value label (setValue leaves the label).
	public void resetSlider( Event m, int cmd, float v, String label )
	{{
		Gadget g = m.gadget.osd.findGadget( this, cmd );
		if (g)
		{{
			g.setValue( v );
			((Slider)g).changeVLabelText( label );
		}}
	}}

	public int isTuneable()
	{{
		return 1;
	}}

	public void buildTuningMenu( Menu m )
	{{
		old_damping = damping;
		old_rebound_factor = rebound_factor;
		old_fast_rebound = fast_rebound;
		m.addItem( "Bound damping", 1, damping, min_damping, max_damping, 61, null ).changeVLabelText( Float.toString(damping, "   %1.0f N/m/s"));
		m.addItem( "Slow rebound", 2, rebound_factor, min_rebound_factor, max_rebound_factor, 49, null ).changeVLabelText( Float.toString(rebound_factor*100.0, "   %1.0f%%"));
		m.addItem( "Fast rebound", 3, fast_rebound, 0.3, 1.0, 15, null ).changeVLabelText( Float.toString(fast_rebound*100.0, "   %1.0f%%"));
		m.addItem( "Reset to factory defaults", 0 );
	}}

	public void endTuningSession( int cancelled )
	{{
		if( cancelled )
			fast_rebound = old_fast_rebound;
		super.endTuningSession( cancelled );
	}}

	public void handleMessage( Event m )
	{{
		if( m.cmd == 0 )
		{{
			fast_rebound = 0.55;
			resetSlider( m, 3, fast_rebound, Float.toString(fast_rebound*100.0, "   %1.0f%%") );
			super.handleMessage( m );
			resetSlider( m, 1, damping, Float.toString(damping, "   %1.0f N/m/s") );
			resetSlider( m, 2, rebound_factor, Float.toString(rebound_factor*100.0, "   %1.0f%%") );
		}}
		else
		if( m.cmd == 1 )
		{{
			damping = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(damping, "   %1.0f N/m/s"));
		}}
		else
		if( m.cmd == 3 )
		{{
			fast_rebound = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(fast_rebound*100.0, "   %1.0f%%"));
		}}
		else
			super.handleMessage( m );
	}}
}}
"""


def spring_source(pkg, cls, base, text):
    tuning = TUNING.format(restore="			height = old_height;")
    return f"""package java.game.parts.running_gear.{pkg};

{imports(text)}import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// {base}: ride height, the spring perch moving the whole spring.
public class {cls} extends {base}
{{
	float	factory_restlength, factory_minlength, factory_maxlength;
	float	height = 0.0;	// mm added to the factory ride height
	float	old_height;

	public {cls}( int id )
	{{
		super( id );
		factory_restlength = restlength;
		factory_minlength = minlength;
		factory_maxlength = maxlength;
		name = name + " (adjustable)";
		value = value * 1.5;
	}}

	public void updatevariables()
	{{
		// The spring perch of a coilover: the whole spring moves, its rest,
		// shortest and longest lengths together.
		restlength = factory_restlength + height/1000.0;
		minlength = factory_minlength + height/1000.0;
		maxlength = factory_maxlength + height/1000.0;
		super.updatevariables();
	}}

	public void save( File saveGame )
	{{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( height );
	}}

	public void load( File saveGame )
	{{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			height = saveGame.readFloat();
	}}

	public void buildTuningMenu( Menu m )
	{{
		old_height = height;
		m.addItem( "Ride height", 1, height, -60.0, 30.0, 91, null ).changeVLabelText( Float.toString(height, "   %1.0f mm"));
		m.addItem( "Reset to factory defaults", 0 );
	}}
{tuning}
	public void handleMessage( Event m )
	{{
		if( m.cmd == 0 )
		{{
			height = 0.0;
			resetSlider( m, 1, height, Float.toString(height, "   %1.0f mm") );
		}}
		else
		if( m.cmd == 1 )
		{{
			height = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(height, "   %1.0f mm"));
		}}
	}}
}}
"""


def sway_source(pkg, cls, base, text):
    tuning = TUNING.format(restore="			force = old_force;")
    return f"""package java.game.parts.running_gear.{pkg};

{imports(text)}import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// {base}: stiffness from 0 (disconnected) to twice the factory bar.
public class {cls} extends {base}
{{
	float	factory_force;
	float	old_force;

	public {cls}( int id )
	{{
		super( id );
		factory_force = force;
		name = name_prefix + " adjustable anti-roll bar";
		value = value * 1.5;
	}}

	public void calcStuffs()
	{{
		super.calcStuffs();
		name = name_prefix + " adjustable anti-roll bar";
	}}

	public void save( File saveGame )
	{{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( force );
	}}

	public void load( File saveGame )
	{{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			force = saveGame.readFloat();
	}}

	public void buildTuningMenu( Menu m )
	{{
		old_force = force;
		m.addItem( "Stiffness", 1, force, 0.0, factory_force * 2.0, 41, null ).changeVLabelText( Float.toString(force, "   %1.0f N/m"));
		m.addItem( "Reset to factory defaults", 0 );
	}}
{tuning}
	public void handleMessage( Event m )
	{{
		if( m.cmd == 0 )
		{{
			force = factory_force;
			resetSlider( m, 1, force, Float.toString(force, "   %1.0f N/m") );
		}}
		else
		if( m.cmd == 1 )
		{{
			force = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(force, "   %1.0f N/m"));
		}}
	}}
}}
"""


def with_osd_reset(src):
    """The menu's Reset item is a button: the OSD calls the part's
    osdCommand(0), not handleMessage, so the reset lives in resetDefaults()
    and finds the sliders through the menu's Osd (#551)."""
    m = re.search(r"\t\tif\( m\.cmd == 0 \)\r?\n\t\t\{\r?\n(.*?)\t\t\}\r?\n", src, re.S)
    body = m.group(1).replace("resetSlider( m, ", "resetSlider( ")
    body = body.replace("\t\t\tsuper.handleMessage( m );\n",
                        "\t\t\tdamping = default_damping;\n\t\t\trebound_factor = default_rebound_factor;\n")
    src = src.replace(m.group(0), "\t\tif( m.cmd == 0 )\n\t\t\tresetDefaults();\n", 1)
    src = src.replace("resetSlider( m, ", "resetSlider( ")
    src = src.replace("public void resetSlider( Event m, int cmd, float v, String label )",
                      "public void resetSlider( int cmd, float v, String label )")
    src = src.replace("Gadget g = m.gadget.osd.findGadget( this, cmd );",
                      "Gadget g = null;\n\t\tif (tune_osd)\n\t\t\tg = tune_osd.findGadget( this, cmd );")
    src = src.replace("\tpublic void buildTuningMenu( Menu m )\n\t{\n",
                      "\tpublic void buildTuningMenu( Menu m )\n\t{\n\t\ttune_osd = m.osd;\n", 1)
    extra = ("\tOsd\ttune_osd;\t// the tuning menu's, for the reset\n\n"
             "\tpublic void resetDefaults()\n\t{\n" + body + "\t}\n\n"
             "\tpublic void osdCommand( int cmd )\n\t{\n\t\tif (cmd == 0)\n\t\t\tresetDefaults();\n\t}\n\n")
    return src.replace("\tpublic int isTuneable()", extra + "\tpublic int isTuneable()", 1)


def sources_phase(stock_sources, patch, game):
    parts = {e["text"].split("\r\n")[0].rsplit(BS, 1)[-1][:-6]: e
             for e in rpk_entries(os.path.join(game, "parts.rpk"))
             if e["ty"] == 8 and e["text"].startswith("script parts" + BS + "running_gear")}
    rows = []
    for prefix in CARS:
        for kind, folder, pkg, pattern in KINDS:
            base = pattern.format(p=prefix)
            cls = base + "_adj"
            text = base_source(patch, stock_sources, folder, base)
            if kind in ("strut", "arm"):
                src = strut_source(pkg, cls, base, text, kind == "strut")
            elif kind == "shock":
                src = shock_source(pkg, cls, base, text)
            elif kind == "spring":
                src = spring_source(pkg, cls, base, text)
            else:
                src = sway_source(pkg, cls, base, text)
            src = with_osd_reset(src)
            out = os.path.join(patch, "parts", "running_gear", "scripts", folder, "src", cls + ".java")
            os.makedirs(os.path.dirname(out), exist_ok=True)
            open(out, "w", encoding="latin1", newline="\r\n").write(src)
            entry = parts[base]
            lines = entry["text"].split("\r\n")
            script = lines[0].rsplit(BS, 1)[0] + BS + cls + ".class"
            text_out = "\r\n".join([script] + [l for l in lines[1:] if l]) + "\r\n"
            rows.append(["parts.rpk", entry["sup"], 8, 0, f"s551_{entry['id']:x}", text_out])
    with open(LIST, "w", newline="\n") as f:
        f.write("# OpenSLRR #551 (gen_race_suspension.py): pack, super, typeof, flags, alias, text\n")
        for r in rows:
            f.write(json.dumps(r) + "\n")
    print(len(rows), "adjustable parts")


def cars_phase(patch):
    ids = {}
    for e in rpk_entries(os.path.join(patch, "parts.rpk")):
        if e["ty"] == 8 and "_adj.class" in e["text"]:
            ids[e["text"].split("\r\n")[0].rsplit(BS, 1)[-1][:-10]] = e["id"]
    for prefix, (data, car) in CARS.items():
        targets = [os.path.join(patch, "cars", "racers", data, "scripts", "src", car + ".java"),
                   os.path.join(patch, "parts", "scripts", "rgkits", "src", f"kit_{car}_running_gear.java")]
        for path in targets:
            text = open(path, encoding="latin1", newline="").read()
            count = 0
            for kind, folder, pkg, pattern in KINDS:
                base = pattern.format(p=prefix)
                new = ids[base]

                def swap(m):
                    nonlocal count
                    count += 1
                    return f"parts:0x{new:08X}r{m.group(1)}"
                text = re.sub(r"parts:0x[0-9A-Fa-f]{8}r(\s*\)?\s*;\s*//\s*\"?" + re.escape(base) + r"\b)",
                              swap, text)
            open(path, "w", encoding="latin1", newline="").write(text)
            print(os.path.basename(path), count, "references")


if __name__ == "__main__":
    if sys.argv[1:2] == ["sources"] and len(sys.argv) == 5:
        sources_phase(sys.argv[2], sys.argv[3], sys.argv[4])
    elif sys.argv[1:2] == ["cars"] and len(sys.argv) == 3:
        cars_phase(sys.argv[2])
    else:
        raise SystemExit(__doc__)
