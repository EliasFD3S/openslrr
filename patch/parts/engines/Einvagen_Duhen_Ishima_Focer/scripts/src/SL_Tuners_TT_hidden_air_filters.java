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
public class SL_Tuners_TT_hidden_air_filters extends AirFilter
{
	public SL_Tuners_TT_hidden_air_filters( int id )
	{
		super( id );
		name = "SL Tuners twin-turbo hidden air filters";
		description = "Two cotton filters hidden behind the bumper, for the twin-turbo set.";

		value = tHUF2USD(130);
		stock_max_air_consumption = 0.3;
		dusted_efficiency = 0.25;
		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
