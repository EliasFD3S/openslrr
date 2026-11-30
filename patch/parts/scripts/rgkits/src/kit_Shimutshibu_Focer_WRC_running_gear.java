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
		inv.insertItem( parts:0x00000215r ); // Focer_WRC_FL_McPherson_strut
		inv.insertItem( parts:0x00000216r ); // Focer_WRC_FR_McPherson_strut
		inv.insertItem( parts:0x00000217r ); // Focer_WRC_RL_trailing_arm
		inv.insertItem( parts:0x00000218r ); // Focer_WRC_RR_trailing_arm
		inv.insertItem( parts:0x000001D4r ); // shock_absorber_Focer_WRC_front
		inv.insertItem( parts:0x000001D4r ); // shock_absorber_Focer_WRC_front
		inv.insertItem( parts:0x000001D5r ); // shock_absorber_Focer_WRC_rear
		inv.insertItem( parts:0x000001D5r ); // shock_absorber_Focer_WRC_rear
		inv.insertItem( parts:0x000001EAr ); // spring_Focer_WRC_front
		inv.insertItem( parts:0x000001EAr ); // spring_Focer_WRC_front
		inv.insertItem( parts:0x000001EBr ); // spring_Focer_WRC_rear
		inv.insertItem( parts:0x000001EBr ); // spring_Focer_WRC_rear
		inv.insertItem( parts:0x0000017Ar ); // brake_Focer_WRC_front
		inv.insertItem( parts:0x0000017Ar ); // brake_Focer_WRC_front
		inv.insertItem( parts:0x0000017Br ); // brake_Focer_WRC_rear
		inv.insertItem( parts:0x0000017Br ); // brake_Focer_WRC_rear
		inv.insertItem( parts:0x000001A7r ); // swaybar_Focer_WRC_front
		inv.insertItem( parts:0x000001A9r ); // swaybar_Focer_WRC_rear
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
