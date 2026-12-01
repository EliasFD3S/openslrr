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
public class Ishima_WR_RH5_turbocharger extends TurboCharger
{
	public Ishima_WR_RH5_turbocharger( int id )
	{
		super( id );
		name = "Ishima WR RH5 turbocharger";
		description = "A twin-scroll road turbo with a quick response; full boost from about 3,700 rpm. \n Working band 2400 to 7400 RPM; the wastegate opens at 0.80 bar (11.6 psi), adjustable from 0.40 to 1.20 bar.";

		value = tHUF2USD(430);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (2400.0, 7400.0);
		P_turbo_max	= 1.30;
		default_P_turbo_waste	= 0.80;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.70;

		max_waste	= 1.20;
		min_waste	= 0.40;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
