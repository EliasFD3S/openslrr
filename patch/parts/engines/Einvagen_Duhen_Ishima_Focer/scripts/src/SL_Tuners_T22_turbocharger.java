package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.airfueldeliverysystem.*;
import java.game.parts.enginepart.airfueldeliverysystem.charger.*;
import java.game.cars.*;

// OpenSLRR #540 (scripts/merge_turbo_parts.py): merged from the Einvagen_Duhen_Ishima_Focer mod.
public class SL_Tuners_T22_turbocharger extends TurboCharger
{
	public SL_Tuners_T22_turbocharger( int id )
	{
		super( id );
		name = "SL Tuners T22 turbocharger";
		description = "A small ball-bearing turbo that spools early: full boost from about 3,400 rpm. \n Working band 2200 to 7200 RPM; the wastegate opens at 0.90 bar (13.1 psi), adjustable from 0.40 to 1.30 bar.";

		value = tHUF2USD(460);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (2200.0, 7200.0);
		P_turbo_max	= 1.40;
		default_P_turbo_waste	= 0.90;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.72;

		max_waste	= 1.30;
		min_waste	= 0.40;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
