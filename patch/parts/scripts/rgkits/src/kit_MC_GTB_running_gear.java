package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the MC GTB's factory running gear.
public class kit_MC_GTB_running_gear extends Set
{
	public kit_MC_GTB_running_gear( int id )
	{
		super( id );
		name = "MC GTB running gear kit";
		description = "The MC GTB's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000201r ); // MC_GTB_FL_McPherson_strut
		inv.insertItem( parts:0x00000202r ); // MC_GTB_FR_McPherson_strut
		inv.insertItem( parts:0x00000203r ); // MC_GTB_RL_trailing_arm
		inv.insertItem( parts:0x00000204r ); // MC_GTB_RR_trailing_arm
		inv.insertItem( parts:0x000001B7r ); // shock_absorber_MC_GTB_front
		inv.insertItem( parts:0x000001B7r ); // shock_absorber_MC_GTB_front
		inv.insertItem( parts:0x000001B8r ); // shock_absorber_MC_GTB_rear
		inv.insertItem( parts:0x000001B8r ); // shock_absorber_MC_GTB_rear
		inv.insertItem( parts:0x000001E0r ); // spring_MC_GTB_front
		inv.insertItem( parts:0x000001E0r ); // spring_MC_GTB_front
		inv.insertItem( parts:0x000001E1r ); // spring_MC_GTB_rear
		inv.insertItem( parts:0x000001E1r ); // spring_MC_GTB_rear
		inv.insertItem( parts:0x00000170r ); // brake_MC_GTB_front
		inv.insertItem( parts:0x00000170r ); // brake_MC_GTB_front
		inv.insertItem( parts:0x00000171r ); // brake_MC_GTB_rear
		inv.insertItem( parts:0x00000171r ); // brake_MC_GTB_rear
		inv.insertItem( parts:0x0000019Br ); // swaybar_MC_GTB_front
		inv.insertItem( parts:0x0000019Cr ); // swaybar_MC_GTB_rear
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
