package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the MC GTLE's factory running gear.
public class kit_MC_GTLE_running_gear extends Set
{
	public kit_MC_GTLE_running_gear( int id )
	{
		super( id );
		name = "MC GTLE running gear kit";
		description = "The MC GTLE's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000205r ); // MC_GTLE_FL_McPherson_strut
		inv.insertItem( parts:0x00000206r ); // MC_GTLE_FR_McPherson_strut
		inv.insertItem( parts:0x00000207r ); // MC_GTLE_RL_trailing_arm
		inv.insertItem( parts:0x00000208r ); // MC_GTLE_RR_trailing_arm
		inv.insertItem( parts:0x000001B9r ); // shock_absorber_MC_GTLE_front
		inv.insertItem( parts:0x000001B9r ); // shock_absorber_MC_GTLE_front
		inv.insertItem( parts:0x000001BAr ); // shock_absorber_MC_GTLE_rear
		inv.insertItem( parts:0x000001BAr ); // shock_absorber_MC_GTLE_rear
		inv.insertItem( parts:0x000001E2r ); // spring_MC_GTLE_front
		inv.insertItem( parts:0x000001E2r ); // spring_MC_GTLE_front
		inv.insertItem( parts:0x000001E3r ); // spring_MC_GTLE_rear
		inv.insertItem( parts:0x000001E3r ); // spring_MC_GTLE_rear
		inv.insertItem( parts:0x00000172r ); // brake_MC_GTLE_front
		inv.insertItem( parts:0x00000172r ); // brake_MC_GTLE_front
		inv.insertItem( parts:0x00000173r ); // brake_MC_GTLE_rear
		inv.insertItem( parts:0x00000173r ); // brake_MC_GTLE_rear
		inv.insertItem( parts:0x0000019Dr ); // swaybar_MC_GTLE_front
		inv.insertItem( parts:0x0000019Fr ); // swaybar_MC_GTLE_rear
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
