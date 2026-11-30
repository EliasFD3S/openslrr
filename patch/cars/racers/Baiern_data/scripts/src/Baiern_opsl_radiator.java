package java.game.cars;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;

// OpenSLRR #553 (scripts/gen_radiators.py).
public class Baiern_opsl_radiator extends Radiator
{
	public Baiern_opsl_radiator( int id )
	{
		super( id );
		name = "Baiern CoupeSport radiator";
		description = "The stock copper-brass radiator. It moves 2.47 kW per degree of coolant over the air at 100 km/h.";
		cooling = 2.47;

		value = tHUF2USD(120);
		brand_new_prestige_value = 40.0;
	}
}
