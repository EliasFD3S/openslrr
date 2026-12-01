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
public class SL_Tuners_F2_turbocharger extends TurboCharger
{
	public SL_Tuners_F2_turbocharger( int id )
	{
		super( id );
		name = "SL Tuners F2 turbocharger";
		description = "A big race turbo: lazy below 5,000 rpm, very strong to the redline. \n Working band 3800 to 9000 RPM; the wastegate opens at 1.20 bar (17.4 psi), adjustable from 0.60 to 1.90 bar.";

		value = tHUF2USD(640);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (3800.0, 9000.0);
		P_turbo_max	= 2.00;
		default_P_turbo_waste	= 1.20;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.75;

		max_waste	= 1.90;
		min_waste	= 0.60;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
