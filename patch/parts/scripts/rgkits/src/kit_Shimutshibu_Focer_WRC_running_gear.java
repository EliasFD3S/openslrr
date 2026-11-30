package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Shimutshibu Focer WRC's factory running gear.
public class kit_Shimutshibu_Focer_WRC_running_gear extends Set
{
	public kit_Shimutshibu_Focer_WRC_running_gear( int id )
	{
		super( id );
		name = "Shimutshibu Focer WRC running gear kit";
		description = "The Shimutshibu Focer WRC's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000038Dr ); // Focer_WRC_FL_McPherson_strut
		inv.insertItem( parts:0x0000038Er ); // Focer_WRC_FR_McPherson_strut
		inv.insertItem( parts:0x0000038Fr ); // Focer_WRC_RL_trailing_arm
		inv.insertItem( parts:0x00000390r ); // Focer_WRC_RR_trailing_arm
		inv.insertItem( parts:0x00000391r ); // shock_absorber_Focer_WRC_front
		inv.insertItem( parts:0x00000391r ); // shock_absorber_Focer_WRC_front
		inv.insertItem( parts:0x00000392r ); // shock_absorber_Focer_WRC_rear
		inv.insertItem( parts:0x00000392r ); // shock_absorber_Focer_WRC_rear
		inv.insertItem( parts:0x00000393r ); // spring_Focer_WRC_front
		inv.insertItem( parts:0x00000393r ); // spring_Focer_WRC_front
		inv.insertItem( parts:0x00000394r ); // spring_Focer_WRC_rear
		inv.insertItem( parts:0x00000394r ); // spring_Focer_WRC_rear
		inv.insertItem( parts:0x0000017Ar ); // brake_Focer_WRC_front
		inv.insertItem( parts:0x0000017Ar ); // brake_Focer_WRC_front
		inv.insertItem( parts:0x0000017Br ); // brake_Focer_WRC_rear
		inv.insertItem( parts:0x0000017Br ); // brake_Focer_WRC_rear
		inv.insertItem( parts:0x00000395r ); // swaybar_Focer_WRC_front
		inv.insertItem( parts:0x00000396r ); // swaybar_Focer_WRC_rear
		inv.insertItem( parts.wheels:0x00000380r ); // rim_Star_II_9_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000380r ); // rim_Star_II_9_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000380r ); // rim_Star_II_9_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000380r ); // rim_Star_II_9_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E9r ); // tyre_245_45_17_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E9r ); // tyre_245_45_17_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E9r ); // tyre_245_45_17_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E9r ); // tyre_245_45_17_9_5_LOD_CATALOG_GARAGE
	}
}
