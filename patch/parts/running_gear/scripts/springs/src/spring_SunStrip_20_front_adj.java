package java.game.parts.running_gear.springs;

import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// spring_SunStrip_20_front: ride height, the spring's rest length moved within its travel.
public class spring_SunStrip_20_front_adj extends spring_SunStrip_20_front
{
	float	factory_restlength;
	float	height = 0.0;	// mm added to the factory ride height
	float	old_height;

	public spring_SunStrip_20_front_adj( int id )
	{
		super( id );
		factory_restlength = restlength;
		name = name + " (adjustable)";
		value = value * 1.5;
	}

	public void updatevariables()
	{
		restlength = factory_restlength + height/1000.0;
		if (restlength > maxlength)
			restlength = maxlength;
		if (restlength < minlength + 0.005)
			restlength = minlength + 0.005;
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
		old_height = height;
		m.addItem( "Ride height", 1, height, -40.0, 20.0, 61, null ).changeVLabelText( Float.toString(height, "   %1.0f mm"));
		m.addItem( "Reset to factory defaults", 0 );
	}

	// Reset (#551): the slider and its value label (setValue leaves the label).
	public void resetSlider( Event m, int cmd, float v, String label )
	{
		Gadget g = m.gadget.osd.findGadget( this, cmd );
		if (g)
		{
			g.setValue( v );
			((Slider)g).changeVLabelText( label );
		}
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
		{
			height = 0.0;
			resetSlider( m, 1, height, Float.toString(height, "   %1.0f mm") );
		}
		else
		if( m.cmd == 1 )
		{
			height = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(height, "   %1.0f mm"));
		}
	}
}
