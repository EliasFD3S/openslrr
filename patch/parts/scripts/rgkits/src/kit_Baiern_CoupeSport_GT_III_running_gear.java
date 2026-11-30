package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Baiern CoupeSport GT III's factory running gear.
public class kit_Baiern_CoupeSport_GT_III_running_gear extends Set
{
	public kit_Baiern_CoupeSport_GT_III_running_gear( int id )
	{
		super( id );
		name = "Baiern CoupeSport GT III running gear kit";
		description = "The Baiern CoupeSport GT III's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000000F4r ); // Baiern_GT_FL_McPherson_strut
		inv.insertItem( parts:0x000000F5r ); // Baiern_GT_FR_McPherson_strut
		inv.insertItem( parts:0x000000F6r ); // Baiern_GT_RL_trailing_arm
		inv.insertItem( parts:0x000000F7r ); // Baiern_GT_RR_trailing_arm
		inv.insertItem( parts:0x000000ECr ); // shock_absorber_Baiern_GT_front
		inv.insertItem( parts:0x000000ECr ); // shock_absorber_Baiern_GT_front
		inv.insertItem( parts:0x000000EDr ); // shock_absorber_Baiern_GT_rear
		inv.insertItem( parts:0x000000EDr ); // shock_absorber_Baiern_GT_rear
		inv.insertItem( parts:0x000000F2r ); // spring_Baiern_GT_front
		inv.insertItem( parts:0x000000F2r ); // spring_Baiern_GT_front
		inv.insertItem( parts:0x000000F3r ); // spring_Baiern_GT_rear
		inv.insertItem( parts:0x000000F3r ); // spring_Baiern_GT_rear
		inv.insertItem( parts:0x000000DAr ); // brake_Baiern_GT_front
		inv.insertItem( parts:0x000000DAr ); // brake_Baiern_GT_front
		inv.insertItem( parts:0x000000DBr ); // brake_Baiern_GT_rear
		inv.insertItem( parts:0x000000DBr ); // brake_Baiern_GT_rear
		inv.insertItem( parts:0x0000021Dr ); // swaybar_Baiern_GT_front
		inv.insertItem( parts:0x0000021Er ); // swaybar_Baiern_GT_rear
		inv.insertItem( parts.wheels:0x00000400r ); // rim_Baiern_DTM_11_0_19_ET__25_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000400r ); // rim_Baiern_DTM_11_0_19_ET__25_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000402r ); // rim_Baiern_DTM_13_0_19_ET__40_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000402r ); // rim_Baiern_DTM_13_0_19_ET__40_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000406r ); // tyre_295_20_19_13_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000406r ); // tyre_295_20_19_13_0_LOD_CATALOG_GARAGE
	}
}
