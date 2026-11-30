package java.game.parts.running_gear.fr_susp;

import java.game.parts.*;
import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// SunStrip_20_FR_McPherson_strut: camber and toe, and caster (the top mount moved fore and aft).
public class SunStrip_20_FR_McPherson_strut_adj extends SunStrip_20_FR_McPherson_strut
{
	float	factory_camber, factory_toe;
	float	caster = 0.0;	// degrees added to the factory caster
	float	old_camber, old_toe, old_caster;

	public SunStrip_20_FR_McPherson_strut_adj( int id )
	{
		super( id );
		name = name + " (adjustable)";
		value = value * 1.6;
		factory_camber = camber;
		factory_toe = toe;
	}

	public void updatevariables()
	{
		float tuned = camber;
		camber = factory_camber;
		super.updatevariables();
		camber = tuned;
		// A strut's camber and caster come from its top mount: the fit lays
		// the hub along the strut, so the offsets move the top mount (camber
		// plates), inboard for negative camber, rearward for more caster.
		if ((caster != 0.0 || camber != factory_camber) && the_car)
		{
			WheelRef wheel = the_car.getWheel(getWheelID());
			if (wheel)
			{
				float tc = Math.tan(caster*DEG2RAD);
				// 0.84: the lower joint stands above the hub point the strut's
				// height is measured from (measured: 4 deg asked gave 4.75).
				float tx = -0.84*side*Math.tan((camber - factory_camber)*DEG2RAD);
				wheel.setHub( 0.0000,
				              0.0770, -0.0430, -0.0040,
				              -0.0710, 0.4065, 0.0198,
				              -0.1565 + (0.7503 - (-0.0430))*tx, 0.7503, 0.0326 + (0.7503 - (-0.0430))*tc );
			}
		}
	}

	public void save( File saveGame )
	{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( camber );
		saveGame.write( toe );
		saveGame.write( caster );
	}

	public void load( File saveGame )
	{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
		{
			camber = saveGame.readFloat();
			toe = saveGame.readFloat();
			caster = saveGame.readFloat();
		}
	}

	public void buildTuningMenu( Menu m )
	{
		tune_osd = m.osd;
		old_camber = camber;
		old_toe = toe;
		old_caster = caster;
		m.addItem( "Camber", 1, camber, -5.0, 1.0, 61, null ).changeVLabelText( Float.toString(camber, "   %1.1f deg"));
		m.addItem( "Toe (in +)", 2, toe, -0.5, 0.5, 41, null ).changeVLabelText( Float.toString(toe, "   %1.2f deg"));
		m.addItem( "Caster", 3, caster, -2.0, 3.0, 21, null ).changeVLabelText(Float.toString(caster, "   %1.2f deg"));
		m.addItem( "Reset to factory defaults", 0 );
	}

	// Reset (#551): the slider and its value label (setValue leaves the label).
	public void resetSlider( int cmd, float v, String label )
	{
		Gadget g = null;
		if (tune_osd)
			g = tune_osd.findGadget( this, cmd );
		if (g)
		{
			g.setValue( v );
			((Slider)g).changeVLabelText( label );
		}
	}

	Osd	tune_osd;	// the tuning menu's, for the reset

	public void resetDefaults()
	{
			camber = factory_camber;
			toe = factory_toe;
			caster = 0.0;
			resetSlider( 1, camber, Float.toString(camber, "   %1.1f deg") );
			resetSlider( 2, toe, Float.toString(toe, "   %1.2f deg") );
			resetSlider( 3, caster, Float.toString(caster, "   %1.2f deg") );
	}

	public void osdCommand( int cmd )
	{
		if (cmd == 0)
			resetDefaults();
	}

	public int isTuneable()
	{
		return 1;
	}

	public void endTuningSession( int cancelled )
	{
		if( cancelled )
		{
			camber = old_camber;
			toe = old_toe;
			caster = old_caster;
		}
		else
		{
			GameLogic.spendTime(5*60);
			getCar_LocalVersion();
			if (the_car)
				the_car.forceUpdate();
		}
	}

	public void handleMessage( Event m )
	{
		if( m.cmd == 0 )
			resetDefaults();
		else
		if( m.cmd == 1 )
		{
			camber = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(camber, "   %1.1f deg"));
		}
		else
		if( m.cmd == 2 )
		{
			toe = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(toe, "   %1.2f deg"));
		}
		else
		if( m.cmd == 3 )
		{
			caster = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(caster, "   %1.2f deg"));
		}
	}
}
