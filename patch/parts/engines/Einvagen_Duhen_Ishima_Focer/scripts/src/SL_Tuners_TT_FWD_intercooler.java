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
public class SL_Tuners_TT_FWD_intercooler extends AirCooler
{
	public SL_Tuners_TT_FWD_intercooler( int id )
	{
		super( id );
		name = "SL Tuners twin-turbo intercooler (FWD)";
		description = "A large intercooler for the twin-turbo set, front-drive cars. Effectiveness 85%.";

		value = tHUF2USD(170);
		brand_new_prestige_value = 16.76;
		efficiency = 0.85;

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
