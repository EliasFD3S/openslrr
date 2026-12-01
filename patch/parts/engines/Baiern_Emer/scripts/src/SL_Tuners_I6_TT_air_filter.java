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
public class SL_Tuners_I6_TT_air_filter extends AirFilter
{
	public SL_Tuners_I6_TT_air_filter( int id )
	{
		super( id );
		name = "SL Tuners inline-6 twin-turbo air filter";
		description = "The air filter of the inline-6 twin-turbo kit.";

		value = tHUF2USD(86);
		stock_max_air_consumption = 0.3;
		dusted_efficiency = 0.25;
		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
