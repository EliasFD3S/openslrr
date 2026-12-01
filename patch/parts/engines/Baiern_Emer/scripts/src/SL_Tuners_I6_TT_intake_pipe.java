package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.airfueldeliverysystem.*;
import java.game.parts.enginepart.airfueldeliverysystem.charger.*;
import java.game.cars.*;

// OpenSLRR #540 (scripts/merge_turbo_parts.py): merged from the MP_i6 mod.
public class SL_Tuners_I6_TT_intake_pipe extends EnginePart
{
	public SL_Tuners_I6_TT_intake_pipe( int id )
	{
		super( id );
		name = "SL Tuners inline-6 twin-turbo intake pipe";
		description = "The intake pipe of the inline-6 twin-turbo kit.";

		value = tHUF2USD(13);
		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}

	public String isDynoable()
	{
		if (!partOnSlot(22))
			return "the SL Tuners inline-6 twin-turbo intake pipe is missing its air filter.";
		return super.isDynoable();
	}
}
