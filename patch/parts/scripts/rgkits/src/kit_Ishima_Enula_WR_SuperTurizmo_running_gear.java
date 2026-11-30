package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Ishima Enula WR SuperTurizmo's factory running gear.
public class kit_Ishima_Enula_WR_SuperTurizmo_running_gear extends Set
{
	public kit_Ishima_Enula_WR_SuperTurizmo_running_gear( int id )
	{
		super( id );
		name = "Ishima Enula WR SuperTurizmo running gear kit";
		description = "The Ishima Enula WR SuperTurizmo's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00004194r ); // WRS_FL_McPherson_strut
		inv.insertItem( parts:0x00004195r ); // WRS_FR_McPherson_strut
		inv.insertItem( parts:0x00004196r ); // WRS_RL_trailing_arm
		inv.insertItem( parts:0x00004197r ); // WRS_RR_trailing_arm
		inv.insertItem( parts:0x00000163r ); // shock_absorber_Ishima_WRS_front
		inv.insertItem( parts:0x00000163r ); // shock_absorber_Ishima_WRS_front
		inv.insertItem( parts:0x00000164r ); // shock_absorber_Ishima_WRS_rear
		inv.insertItem( parts:0x00000164r ); // shock_absorber_Ishima_WRS_rear
		inv.insertItem( parts:0x00000165r ); // spring_Ishima_WRS_front
		inv.insertItem( parts:0x00000165r ); // spring_Ishima_WRS_front
		inv.insertItem( parts:0x00000166r ); // spring_Ishima_WRS_rear
		inv.insertItem( parts:0x00000166r ); // spring_Ishima_WRS_rear
		inv.insertItem( parts:0x00000161r ); // brake_Ishima_WRS_front
		inv.insertItem( parts:0x00000161r ); // brake_Ishima_WRS_front
		inv.insertItem( parts:0x00000162r ); // brake_Ishima_WRS_rear
		inv.insertItem( parts:0x00000162r ); // brake_Ishima_WRS_rear
		inv.insertItem( parts:0x00000197r ); // swaybar_Ishima_WRS_front
		inv.insertItem( parts:0x00000198r ); // swaybar_Ishima_WRS_rear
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
