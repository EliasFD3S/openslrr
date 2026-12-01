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
public class SL_Tuners_TT_turbocharger extends TurboCharger
{
	public SL_Tuners_TT_turbocharger( int id )
	{
		super( id );
		name = "SL Tuners twin-turbo set";
		description = "Two turbochargers on the SL Tuners twin-turbo header: full boost from about 4,700 rpm. \n Working band 3200 to 9200 RPM; the wastegate opens at 1.30 bar (18.9 psi), adjustable from 0.60 to 2.00 bar.";

		value = tHUF2USD(760);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (3200.0, 9200.0);
		P_turbo_max	= 2.20;
		default_P_turbo_waste	= 1.30;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.76;

		max_waste	= 2.00;
		min_waste	= 0.60;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
