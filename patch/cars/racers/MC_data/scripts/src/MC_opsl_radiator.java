package java.game.cars;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;

// OpenSLRR #553 (scripts/gen_radiators.py).
public class MC_opsl_radiator extends Radiator
{
	public MC_opsl_radiator( int id )
	{
		super( id );
		name = "MC radiator";
		description = "The stock copper-brass radiator. It moves 2.89 kW per degree of coolant over the air at 100 km/h.";
		cooling = 2.89;

		value = tHUF2USD(120);
		brand_new_prestige_value = 40.0;
	}
}
