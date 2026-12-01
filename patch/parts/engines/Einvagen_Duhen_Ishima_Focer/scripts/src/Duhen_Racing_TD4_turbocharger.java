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
public class Duhen_Racing_TD4_turbocharger extends TurboCharger
{
	public Duhen_Racing_TD4_turbocharger( int id )
	{
		super( id );
		name = "Duhen Racing TD4 turbocharger";
		description = "A versatile street turbo: full boost from about 4,000 rpm to 6,500. \n Working band 2800 to 7800 RPM; the wastegate opens at 1.00 bar (14.5 psi), adjustable from 0.50 to 1.40 bar.";

		value = tHUF2USD(490);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (2800.0, 7800.0);
		P_turbo_max	= 1.50;
		default_P_turbo_waste	= 1.00;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.72;

		max_waste	= 1.40;
		min_waste	= 0.50;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
