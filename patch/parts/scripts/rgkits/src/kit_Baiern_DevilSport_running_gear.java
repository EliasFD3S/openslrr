package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Baiern DevilSport's factory running gear.
public class kit_Baiern_DevilSport_running_gear extends Set
{
	public kit_Baiern_DevilSport_running_gear( int id )
	{
		super( id );
		name = "Baiern DevilSport running gear kit";
		description = "The Baiern DevilSport's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000010Cr ); // Baiern_DS_FL_McPherson_strut
		inv.insertItem( parts:0x0000010Dr ); // Baiern_DS_FR_McPherson_strut
		inv.insertItem( parts:0x0000010Er ); // Baiern_DS_RL_trailing_arm
		inv.insertItem( parts:0x0000010Fr ); // Baiern_DS_RR_trailing_arm
		inv.insertItem( parts:0x000000E7r ); // shock_absorber_Baiern_DS_front
		inv.insertItem( parts:0x000000E7r ); // shock_absorber_Baiern_DS_front
		inv.insertItem( parts:0x000000EBr ); // shock_absorber_Baiern_DS_rear
		inv.insertItem( parts:0x000000EBr ); // shock_absorber_Baiern_DS_rear
		inv.insertItem( parts:0x000000F0r ); // spring_Baiern_DS_front
		inv.insertItem( parts:0x000000F0r ); // spring_Baiern_DS_front
		inv.insertItem( parts:0x000000F1r ); // spring_Baiern_DS_rear
		inv.insertItem( parts:0x000000F1r ); // spring_Baiern_DS_rear
		inv.insertItem( parts:0x000000D8r ); // brake_Baiern_DS_front
		inv.insertItem( parts:0x000000D8r ); // brake_Baiern_DS_front
		inv.insertItem( parts:0x000000D9r ); // brake_Baiern_DS_rear
		inv.insertItem( parts:0x000000D9r ); // brake_Baiern_DS_rear
		inv.insertItem( parts:0x0000021Br ); // swaybar_Baiern_DS_front
		inv.insertItem( parts:0x0000021Cr ); // swaybar_Baiern_DS_rear
		inv.insertItem( parts.wheels:0x000003ACr ); // rim_Blossom_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003ACr ); // rim_Blossom_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003A0r ); // rim_Blossom_10_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003A0r ); // rim_Blossom_10_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003F7r ); // tyre_275_40_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003F7r ); // tyre_275_40_19_11_0_LOD_CATALOG_GARAGE
	}
}
