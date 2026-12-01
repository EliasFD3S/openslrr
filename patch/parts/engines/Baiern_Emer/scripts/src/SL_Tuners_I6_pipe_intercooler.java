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
public class SL_Tuners_I6_pipe_intercooler extends AirCooler
{
	public SL_Tuners_I6_pipe_intercooler( int id )
	{
		super( id );
		name = "SL Tuners inline-6 pipe intercooler";
		description = "A small intercooler that replaces the charge pipe. Effectiveness 62%.";

		value = tHUF2USD(140);
		brand_new_prestige_value = 16.76;
		efficiency = 0.62;

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
