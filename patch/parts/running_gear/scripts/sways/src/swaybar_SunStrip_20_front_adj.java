package java.game.parts.running_gear.sways;

import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// swaybar_SunStrip_20_front: stiffness from 0 (disconnected) to twice the factory bar.
public class swaybar_SunStrip_20_front_adj extends swaybar_SunStrip_20_front
{
	float	factory_force;
	float	old_force;

	public swaybar_SunStrip_20_front_adj( int id )
	{
		super( id );
		factory_force = force;
		name = name_prefix + " adjustable anti-roll bar";
		value = value * 1.5;
	}

	public void calcStuffs()
	{
		super.calcStuffs();
		name = name_prefix + " adjustable anti-roll bar";
	}

	public void save( File saveGame )
	{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( force );
	}

	public void load( File saveGame )
	{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			force = saveGame.readFloat();
	}

	public void buildTuningMenu( Menu m )
	{
		tune_osd = m.osd;
		old_force = force;
		m.addItem( "Stiffness", 1, force, 0.0, factory_force * 2.0, 41, null ).changeVLabelText( Float.toString(force, "   %1.0f N/m"));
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
			force = factory_force;
			resetSlider( 1, force, Float.toString(force, "   %1.0f N/m") );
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
			force = old_force;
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
			force = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(force, "   %1.0f N/m"));
		}
	}
}
