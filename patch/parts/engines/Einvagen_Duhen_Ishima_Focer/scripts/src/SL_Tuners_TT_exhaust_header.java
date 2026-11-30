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
public class SL_Tuners_TT_exhaust_header extends ExhaustHeader
{
	public SL_Tuners_TT_exhaust_header( int id )
	{
		super( id );
		name = "SL Tuners twin-turbo exhaust header";
		description = "The exhaust header for the SL Tuners twin-turbo set.";

		value = tHUF2USD(30);
		brand_new_prestige_value = 40.45;
		efficiency = 0.99;

		setMaxWear(kmToMaxWear(210000.0));
	}
}
