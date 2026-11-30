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
public class Einvagen_PerPro_K43_turbocharger extends TurboCharger
{
	public Einvagen_PerPro_K43_turbocharger( int id )
	{
		super( id );
		name = "Einvagen PerPro K43 turbocharger";
		description = "A mid-size turbo for a strong top end: full boost from about 4,300 rpm. \n Working band 3000 to 8000 RPM; the wastegate opens at 1.00 bar (14.5 psi), adjustable from 0.50 to 1.50 bar.";

		value = tHUF2USD(520);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (3000.0, 8000.0);
		P_turbo_max	= 1.60;
		default_P_turbo_waste	= 1.00;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.74;

		max_waste	= 1.50;
		min_waste	= 0.50;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}
}
