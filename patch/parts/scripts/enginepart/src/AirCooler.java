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

public class AirCooler extends EnginePart
{
	// OpenSLRR #540: the intercooler's effectiveness, the share of the
	// compressor's heat it takes back out of the charge (air to air: 0.6 to 0.85).
	float	efficiency = 0.7;

	public AirCooler(){}

	public AirCooler( int id )
	{
		super( id );

		name = "Air coolers";
	}

	public void fillDynoData( DynoData dd, int parentSlot )
	{
		if (efficiency > dd.charger_intercooled)
			dd.charger_intercooled = efficiency;

		super.fillDynoData( dd, parentSlot );
	}
}

