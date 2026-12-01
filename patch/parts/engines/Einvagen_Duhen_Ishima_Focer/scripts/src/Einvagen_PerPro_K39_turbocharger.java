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
public class Einvagen_PerPro_K39_turbocharger extends TurboCharger
{
	public Einvagen_PerPro_K39_turbocharger( int id )
	{
		super( id );
		name = "Einvagen PerPro K39 turbocharger";
		description = "A small low-rpm turbo for torque: full boost from about 2,900 rpm, breathless past 5,000. \n Working band 1800 to 6200 RPM; the wastegate opens at 0.80 bar (11.6 psi), adjustable from 0.40 to 1.00 bar.";

		value = tHUF2USD(380);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (1800.0, 6200.0);
		P_turbo_max	= 1.20;
		default_P_turbo_waste	= 0.80;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.70;

		max_waste	= 1.00;
		min_waste	= 0.40;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
