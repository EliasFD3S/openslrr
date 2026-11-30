package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Einvagen 110 GT's factory running gear.
public class kit_Einvagen_110_GT_running_gear extends Set
{
	public kit_Einvagen_110_GT_running_gear( int id )
	{
		super( id );
		name = "Einvagen 110 GT running gear kit";
		description = "The Einvagen 110 GT's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000013Cr ); // Einvagen_GT_FL_McPherson_strut
		inv.insertItem( parts:0x0000013Ar ); // Einvagen_GT_FR_McPherson_strut
		inv.insertItem( parts:0x00000139r ); // Einvagen_GT_RL_trailing_arm
		inv.insertItem( parts:0x00000138r ); // Einvagen_GT_RR_trailing_arm
		inv.insertItem( parts:0x0000011Er ); // shock_absorber_Einvagen_GT_front
		inv.insertItem( parts:0x0000011Er ); // shock_absorber_Einvagen_GT_front
		inv.insertItem( parts:0x0000011Br ); // shock_absorber_Einvagen_GT_rear
		inv.insertItem( parts:0x0000011Br ); // shock_absorber_Einvagen_GT_rear
		inv.insertItem( parts:0x00000125r ); // spring_Einvagen_GT_front
		inv.insertItem( parts:0x00000125r ); // spring_Einvagen_GT_front
		inv.insertItem( parts:0x00000123r ); // spring_Einvagen_GT_rear
		inv.insertItem( parts:0x00000123r ); // spring_Einvagen_GT_rear
		inv.insertItem( parts:0x00000151r ); // brake_Einvagen_GT_front
		inv.insertItem( parts:0x00000151r ); // brake_Einvagen_GT_front
		inv.insertItem( parts:0x00000150r ); // brake_Einvagen_GT_rear
		inv.insertItem( parts:0x00000150r ); // brake_Einvagen_GT_rear
		inv.insertItem( parts:0x00000185r ); // swaybar_Einvagen_GT_front
		inv.insertItem( parts:0x00000186r ); // swaybar_Einvagen_GT_rear
		inv.insertItem( parts.wheels:0x000002B4r ); // rim_Einvagen_GT_7_0_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B4r ); // rim_Einvagen_GT_7_0_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B4r ); // rim_Einvagen_GT_7_0_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B4r ); // rim_Einvagen_GT_7_0_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003CFr ); // tyre_195_50_16_7_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003CFr ); // tyre_195_50_16_7_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003CFr ); // tyre_195_50_16_7_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003CFr ); // tyre_195_50_16_7_5_LOD_CATALOG_GARAGE
	}
}
