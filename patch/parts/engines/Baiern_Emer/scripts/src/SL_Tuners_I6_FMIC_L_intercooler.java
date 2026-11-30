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
public class SL_Tuners_I6_FMIC_L_intercooler extends AirCooler
{
	public SL_Tuners_I6_FMIC_L_intercooler( int id )
	{
		super( id );
		name = "SL Tuners inline-6 large intercooler";
		description = "A larger front-mount intercooler for the inline-6 twin-turbo kit. Effectiveness 82%.";

		value = tHUF2USD(180);
		brand_new_prestige_value = 16.76;
		efficiency = 0.82;

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
