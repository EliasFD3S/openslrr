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
public class SL_Tuners_FMIC_RWD_intercooler extends AirCooler
{
	public SL_Tuners_FMIC_RWD_intercooler( int id )
	{
		super( id );
		name = "SL Tuners front-mount intercooler (RWD)";
		description = "A chromed front-mount intercooler for rear-drive cars. Effectiveness 80%.";

		value = tHUF2USD(81);
		brand_new_prestige_value = 16.76;
		efficiency = 0.80;

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}
}
