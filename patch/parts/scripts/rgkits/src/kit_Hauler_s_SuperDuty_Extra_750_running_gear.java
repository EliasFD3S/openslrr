package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Hauler's SuperDuty Extra 750's factory running gear.
public class kit_Hauler_s_SuperDuty_Extra_750_running_gear extends Set
{
	public kit_Hauler_s_SuperDuty_Extra_750_running_gear( int id )
	{
		super( id );
		name = "Hauler's SuperDuty Extra 750 running gear kit";
		description = "The Hauler's SuperDuty Extra 750's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000001F8r ); // SuperDuty_750_FL_McPherson_strut
		inv.insertItem( parts:0x000001F9r ); // SuperDuty_750_FR_McPherson_strut
		inv.insertItem( parts:0x000001FAr ); // SuperDuty_750_RL_trailing_arm
		inv.insertItem( parts:0x000001FBr ); // SuperDuty_750_RR_trailing_arm
		inv.insertItem( parts:0x000001B2r ); // shock_absorber_SuperDuty_750_front
		inv.insertItem( parts:0x000001B2r ); // shock_absorber_SuperDuty_750_front
		inv.insertItem( parts:0x000001B3r ); // shock_absorber_SuperDuty_750_rear
		inv.insertItem( parts:0x000001B3r ); // shock_absorber_SuperDuty_750_rear
		inv.insertItem( parts:0x000001DCr ); // spring_SuperDuty_750_front
		inv.insertItem( parts:0x000001DCr ); // spring_SuperDuty_750_front
		inv.insertItem( parts:0x000001DDr ); // spring_SuperDuty_750_rear
		inv.insertItem( parts:0x000001DDr ); // spring_SuperDuty_750_rear
		inv.insertItem( parts:0x00000159r ); // brake_SuperDuty_750_front
		inv.insertItem( parts:0x00000159r ); // brake_SuperDuty_750_front
		inv.insertItem( parts:0x0000015Dr ); // brake_SuperDuty_750_rear
		inv.insertItem( parts:0x0000015Dr ); // brake_SuperDuty_750_rear
		inv.insertItem( parts:0x00000191r ); // swaybar_SuperDuty_750_front
		inv.insertItem( parts:0x00000192r ); // swaybar_SuperDuty_750_rear
		inv.insertItem( parts.wheels:0x00000386r ); // rim_Star_II_9_5_21_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000386r ); // rim_Star_II_9_5_21_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000386r ); // rim_Star_II_9_5_21_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000386r ); // rim_Star_II_9_5_21_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E7r ); // tyre_245_40_21_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E7r ); // tyre_245_40_21_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E7r ); // tyre_245_40_21_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E7r ); // tyre_245_40_21_9_5_LOD_CATALOG_GARAGE
	}
}
