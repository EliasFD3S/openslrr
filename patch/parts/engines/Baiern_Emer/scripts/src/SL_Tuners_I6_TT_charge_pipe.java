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
public class SL_Tuners_I6_TT_charge_pipe extends EnginePart
{
	public SL_Tuners_I6_TT_charge_pipe( int id )
	{
		super( id );
		name = "SL Tuners inline-6 twin-turbo charge pipe";
		description = "Carries the charge from the turbos to the intercooler.";

		value = tHUF2USD(200);
		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}

	public String isDynoable()
	{
		if (!partOnSlot(520))
			return "the SL Tuners inline-6 twin-turbo charge pipe is missing its intercooler.";
		return super.isDynoable();
	}
}
