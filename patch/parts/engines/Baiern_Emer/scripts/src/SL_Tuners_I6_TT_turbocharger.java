package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.airfueldeliverysystem.*;
import java.game.parts.enginepart.airfueldeliverysystem.charger.*;
import java.game.cars.*;

// OpenSLRR #540 (scripts/merge_turbo_parts.py): merged from the MP_i6 mod.
public class SL_Tuners_I6_TT_turbocharger extends TurboCharger
{
	public SL_Tuners_I6_TT_turbocharger( int id )
	{
		super( id );
		name = "SL Tuners inline-6 twin-turbo set";
		description = "Two mid-size turbos for the Baiern and Emer inline-6 engines: full boost from about 3,900 rpm. \n Working band 2600 to 7600 RPM; the wastegate opens at 0.90 bar (13.1 psi), adjustable from 0.40 to 1.50 bar.";

		value = tHUF2USD(799);
		brand_new_prestige_value = 109.30;

		calculateOptandRange (2600.0, 7600.0);
		P_turbo_max	= 1.60;
		default_P_turbo_waste	= 0.90;
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= 0.74;

		max_waste	= 1.50;
		min_waste	= 0.40;
	}

	public void updatevariables()
	{
		setMaxWear(kmToMaxWear(200000.0));
	}

	public String isDynoable()
	{
		if (!partOnSlot(702))
			return "the turbocharger is missing its intake pipe.";
		if (!partOnSlot(703))
			return "the turbocharger is missing its air filter.";
		if (!partOnSlot(704))
			return "the turbocharger is missing its downpipe.";
		if (!partOnSlot(705))
			return "the turbocharger is missing its intercooler pipe.";
		return super.isDynoable();
	}
}
