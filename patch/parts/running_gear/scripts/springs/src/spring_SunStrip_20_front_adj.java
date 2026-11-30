package java.game.parts.running_gear.springs;

import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// spring_SunStrip_20_front: ride height, the spring perch moving the whole spring.
public class spring_SunStrip_20_front_adj extends spring_SunStrip_20_front
{
	float	factory_restlength, factory_minlength, factory_maxlength;
	float	height = 0.0;	// mm added to the factory ride height
	float	old_height;

	public spring_SunStrip_20_front_adj( int id )
	{
		super( id );
		factory_restlength = restlength;
		factory_minlength = minlength;
		factory_maxlength = maxlength;
		name = name + " (adjustable)";
		value = value * 1.5;
	}

	public void updatevariables()
	{
		// The spring perch of a coilover: the whole spring moves, its rest,
		// shortest and longest lengths together.
		restlength = factory_restlength + height/1000.0;
		minlength = factory_minlength + height/1000.0;
		maxlength = factory_maxlength + height/1000.0;
		super.updatevariables();
	}

	public void save( File saveGame )
	{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( height );
	}

	public void load( File saveGame )
	{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			height = saveGame.readFloat();
	}

	public void buildTuningMenu( Menu m )
	{
		tune_osd = m.osd;
		old_height = height;
		m.addItem( "Ride height", 1, height, -60.0, 30.0, 91, null ).changeVLabelText( Float.toString(height, "   %1.0f mm"));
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
			height = 0.0;
			resetSlider( 1, height, Float.toString(height, "   %1.0f mm") );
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
			height = old_height;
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
			height = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(height, "   %1.0f mm"));
		}
	}
}
