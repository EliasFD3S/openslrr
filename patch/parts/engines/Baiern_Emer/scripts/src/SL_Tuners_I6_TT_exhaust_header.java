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
public class SL_Tuners_I6_TT_exhaust_header extends ExhaustHeader
{
	public SL_Tuners_I6_TT_exhaust_header( int id )
	{
		super( id );
		name = "SL Tuners inline-6 twin-turbo exhaust header";
		description = "The exhaust header for the SL Tuners inline-6 twin-turbo kit.";

		value = tHUF2USD(300);
		brand_new_prestige_value = 40.45;
		efficiency = 0.99;

		setMaxWear(kmToMaxWear(210000.0));
	}

	public String isDynoable()
	{
		if (!partOnSlot(700))
			return "the exhaust header is missing its turbochargers.";
		return super.isDynoable();
	}
}
