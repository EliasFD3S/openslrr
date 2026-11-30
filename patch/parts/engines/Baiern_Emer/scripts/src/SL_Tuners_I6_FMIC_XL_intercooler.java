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
public class SL_Tuners_I6_FMIC_XL_intercooler extends AirCooler
{
	public SL_Tuners_I6_FMIC_XL_intercooler( int id )
	{
		super( id );
		name = "SL Tuners inline-6 race intercooler";
		description = "A race intercooler for the inline-6 twin-turbo kit. Effectiveness 86%.";

		value = tHUF2USD(200);
		brand_new_prestige_value = 16.76;
		efficiency = 0.86;

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
