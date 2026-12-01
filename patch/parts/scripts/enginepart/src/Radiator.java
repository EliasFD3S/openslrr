package java.game.parts.enginepart;

import java.render.osd.*;
import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.cars.*;
import java.game.parts.*;
import java.game.parts.bodypart.*;
import java.game.parts.enginepart.*;
import java.game.parts.rgearpart.*;

public class Radiator extends EnginePart
{
	// OpenSLRR #553: the heat the radiator moves, kW per degree of coolant over
	// the air at 100 km/h of airflow (2.0 for a radiator that sets none). The
	// host scales it with the airflow and the radiator's condition.
	float	cooling = 2.0;

	public Radiator( int id )
	{
		super( id );

		name = "Radiator";

		prestige_calc_weight = 10.0;
	}
}

