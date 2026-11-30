package java.game.parts.running_gear.rl_susp;

import java.game.parts.*;
import java.game.parts.rgearpart.*;
import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// Baiern_GT_RL_trailing_arm: camber and toe.
public class Baiern_GT_RL_trailing_arm_adj extends Baiern_GT_RL_trailing_arm
{
	float	factory_camber, factory_toe;
	float	caster = 0.0;	// degrees added to the factory caster
	float	old_camber, old_toe, old_caster;

	public Baiern_GT_RL_trailing_arm_adj( int id )
	{
		super( id );
		name = name + " (adjustable)";
		value = value * 1.6;
		factory_camber = camber;
		factory_toe = toe;
	}

	public void updatevariables()
	{
		super.updatevariables();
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
	}
}
