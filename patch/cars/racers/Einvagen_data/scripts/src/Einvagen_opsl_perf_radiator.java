package java.game.cars;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;

// OpenSLRR #553 (scripts/gen_radiators.py).
public class Einvagen_opsl_perf_radiator extends Radiator
{
	public Einvagen_opsl_perf_radiator( int id )
	{
		super( id );
		name = "SL Tuners aluminium performance radiator (Einvagen)";
		description = "A two-row aluminium racing core, twice as thick as the stock one. It moves 1.86 kW per degree of coolant over the air at 100 km/h.";
		cooling = 1.86;

		value = tHUF2USD(260);
		brand_new_prestige_value = 60.0;
	}
}
