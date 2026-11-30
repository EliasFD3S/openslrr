package java.game.cars;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;

// OpenSLRR #553 (scripts/gen_radiators.py).
public class Focer_opsl_radiator extends Radiator
{
	public Focer_opsl_radiator( int id )
	{
		super( id );
		name = "Shimutshibu Focer radiator";
		description = "The stock copper-brass radiator. It moves 1.95 kW per degree of coolant over the air at 100 km/h.";
		cooling = 1.95;

		value = tHUF2USD(120);
		brand_new_prestige_value = 40.0;
	}
}
