package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Hauler's SuperDuty 500's factory running gear.
public class kit_Hauler_s_SuperDuty_500_running_gear extends Set
{
	public kit_Hauler_s_SuperDuty_500_running_gear( int id )
	{
		super( id );
		name = "Hauler's SuperDuty 500 running gear kit";
		description = "The Hauler's SuperDuty 500's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000001F4r ); // SuperDuty_500_FL_McPherson_strut
		inv.insertItem( parts:0x000001F5r ); // SuperDuty_500_FR_McPherson_strut
		inv.insertItem( parts:0x000001F6r ); // SuperDuty_500_RL_trailing_arm
		inv.insertItem( parts:0x000001F7r ); // SuperDuty_500_RR_trailing_arm
		inv.insertItem( parts:0x000001B0r ); // shock_absorber_SuperDuty_500_front
		inv.insertItem( parts:0x000001B0r ); // shock_absorber_SuperDuty_500_front
		inv.insertItem( parts:0x000001B1r ); // shock_absorber_SuperDuty_500_rear
		inv.insertItem( parts:0x000001B1r ); // shock_absorber_SuperDuty_500_rear
		inv.insertItem( parts:0x000001DAr ); // spring_SuperDuty_500_front
		inv.insertItem( parts:0x000001DAr ); // spring_SuperDuty_500_front
		inv.insertItem( parts:0x000001DBr ); // spring_SuperDuty_500_rear
		inv.insertItem( parts:0x000001DBr ); // spring_SuperDuty_500_rear
		inv.insertItem( parts:0x00000157r ); // brake_SuperDuty_500_front
		inv.insertItem( parts:0x00000157r ); // brake_SuperDuty_500_front
		inv.insertItem( parts:0x00000158r ); // brake_SuperDuty_500_rear
		inv.insertItem( parts:0x00000158r ); // brake_SuperDuty_500_rear
		inv.insertItem( parts:0x0000018Fr ); // swaybar_SuperDuty_500_front
		inv.insertItem( parts:0x00000190r ); // swaybar_SuperDuty_500_rear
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
