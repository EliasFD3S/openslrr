package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the MC GT's factory running gear.
public class kit_MC_GT_running_gear extends Set
{
	public kit_MC_GT_running_gear( int id )
	{
		super( id );
		name = "MC GT running gear kit";
		description = "The MC GT's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000001FCr ); // MC_GT_FL_McPherson_strut
		inv.insertItem( parts:0x000001FDr ); // MC_GT_FR_McPherson_strut
		inv.insertItem( parts:0x000001FEr ); // MC_GT_RL_trailing_arm
		inv.insertItem( parts:0x000001FFr ); // MC_GT_RR_trailing_arm
		inv.insertItem( parts:0x000001B4r ); // shock_absorber_MC_GT_front
		inv.insertItem( parts:0x000001B4r ); // shock_absorber_MC_GT_front
		inv.insertItem( parts:0x000001B5r ); // shock_absorber_MC_GT_rear
		inv.insertItem( parts:0x000001B5r ); // shock_absorber_MC_GT_rear
		inv.insertItem( parts:0x000001DEr ); // spring_MC_GT_front
		inv.insertItem( parts:0x000001DEr ); // spring_MC_GT_front
		inv.insertItem( parts:0x000001DFr ); // spring_MC_GT_rear
		inv.insertItem( parts:0x000001DFr ); // spring_MC_GT_rear
		inv.insertItem( parts:0x0000015Er ); // brake_MC_GT_front
		inv.insertItem( parts:0x0000015Er ); // brake_MC_GT_front
		inv.insertItem( parts:0x0000016Fr ); // brake_MC_GT_rear
		inv.insertItem( parts:0x0000016Fr ); // brake_MC_GT_rear
		inv.insertItem( parts:0x00000199r ); // swaybar_MC_GT_front
		inv.insertItem( parts:0x0000019Ar ); // swaybar_MC_GT_rear
		inv.insertItem( parts.wheels:0x000002BEr ); // rim_MT_Mescaline_9_0_15_ET__20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002BEr ); // rim_MT_Mescaline_9_0_15_ET__20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002BAr ); // rim_MT_Mescaline_10_0_15_ET__40_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002BAr ); // rim_MT_Mescaline_10_0_15_ET__40_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000042Dr ); // tyre_215_50_15_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000042Dr ); // tyre_215_50_15_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000042Br ); // tyre_255_50_15_9_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000042Br ); // tyre_255_50_15_9_5_LOD_CATALOG_GARAGE
	}
}
