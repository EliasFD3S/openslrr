package java.game.parts.running_gear.shocks;

import java.game.parts.rgearpart.*;
import java.render.osd.*;
import java.game.*;

// OpenSLRR #551 (scripts/gen_race_suspension.py): the adjustable version of
// shock_absorber_SunStrip_20_front: bound damping, slow rebound (the rebound factor below the valve's
// knee) and fast rebound (the slope past the knee, WheelRef.setDampingCurve).
public class shock_absorber_SunStrip_20_front_adj extends shock_absorber_SunStrip_20_front
{
	float	fast_rebound = 0.55;	// share of the slow rebound slope past the knee
	float	old_fast_rebound;

	public shock_absorber_SunStrip_20_front_adj( int id )
	{
		super( id );
		min_damping = damping * 0.5;
		max_damping = damping * 2.0;
		rebound_factor_interval = 0.6;
		calcStuffs();
		default_damping = damping;
		default_rebound_factor = rebound_factor;
		name = name + " (adjustable)";
		value = value * 1.8;
	}

	public void updatevariables()
	{
		super.updatevariables();
		WheelRef whl = getWheel();
		if (whl)
			whl.setDampingCurve( 0.10, 0.45, 0.13, fast_rebound );
	}

	public void save( File saveGame )
	{
		super.save( saveGame );
		saveGame.write( 1 );
		saveGame.write( fast_rebound );
	}

	public void load( File saveGame )
	{
		super.load( saveGame );
		int save_ver = saveGame.readInt();
		if (save_ver >= 1)
			fast_rebound = saveGame.readFloat();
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
			fast_rebound = 0.55;
			resetSlider( 3, fast_rebound, Float.toString(fast_rebound*100.0, "   %1.0f%%") );
			damping = default_damping;
			rebound_factor = default_rebound_factor;
			resetSlider( 1, damping, Float.toString(damping, "   %1.0f N/m/s") );
			resetSlider( 2, rebound_factor, Float.toString(rebound_factor*100.0, "   %1.0f%%") );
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

	public void buildTuningMenu( Menu m )
	{
		tune_osd = m.osd;
		old_damping = damping;
		old_rebound_factor = rebound_factor;
		old_fast_rebound = fast_rebound;
		m.addItem( "Bound damping", 1, damping, min_damping, max_damping, 61, null ).changeVLabelText( Float.toString(damping, "   %1.0f N/m/s"));
		m.addItem( "Slow rebound", 2, rebound_factor, min_rebound_factor, max_rebound_factor, 49, null ).changeVLabelText( Float.toString(rebound_factor*100.0, "   %1.0f%%"));
		m.addItem( "Fast rebound", 3, fast_rebound, 0.3, 1.0, 15, null ).changeVLabelText( Float.toString(fast_rebound*100.0, "   %1.0f%%"));
		m.addItem( "Reset to factory defaults", 0 );
	}

	public void endTuningSession( int cancelled )
	{
		if( cancelled )
			fast_rebound = old_fast_rebound;
		super.endTuningSession( cancelled );
	}

	public void handleMessage( Event m )
	{
		if( m.cmd == 0 )
			resetDefaults();
		else
		if( m.cmd == 1 )
		{
			damping = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(damping, "   %1.0f N/m/s"));
		}
		else
		if( m.cmd == 3 )
		{
			fast_rebound = ((Slider)m.gadget).value;
			((Slider)m.gadget).changeVLabelText( Float.toString(fast_rebound*100.0, "   %1.0f%%"));
		}
		else
			super.handleMessage( m );
	}
}
