package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Emer MotorSport Nonus GT II's factory running gear.
public class kit_Emer_MotorSport_Nonus_GT_II_running_gear extends Set
{
	public kit_Emer_MotorSport_Nonus_GT_II_running_gear( int id )
	{
		super( id );
		name = "Emer MotorSport Nonus GT II running gear kit";
		description = "The Emer MotorSport Nonus GT II's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000397r ); // Nonus_GT2_FL_McPherson_strut
		inv.insertItem( parts:0x00000398r ); // Nonus_GT2_FR_McPherson_strut
		inv.insertItem( parts:0x00000399r ); // Nonus_GT2_RL_trailing_arm
		inv.insertItem( parts:0x0000039Ar ); // Nonus_GT2_RR_trailing_arm
		inv.insertItem( parts:0x0000039Br ); // shock_absorber_Nonus_GT2_front
		inv.insertItem( parts:0x0000039Br ); // shock_absorber_Nonus_GT2_front
		inv.insertItem( parts:0x0000039Cr ); // shock_absorber_Nonus_GT2_rear
		inv.insertItem( parts:0x0000039Cr ); // shock_absorber_Nonus_GT2_rear
		inv.insertItem( parts:0x0000039Dr ); // spring_Nonus_GT2_front
		inv.insertItem( parts:0x0000039Dr ); // spring_Nonus_GT2_front
		inv.insertItem( parts:0x0000039Er ); // spring_Nonus_GT2_rear
		inv.insertItem( parts:0x0000039Er ); // spring_Nonus_GT2_rear
		inv.insertItem( parts:0x00000155r ); // brake_Nonus_GT2_front
		inv.insertItem( parts:0x00000155r ); // brake_Nonus_GT2_front
		inv.insertItem( parts:0x00000156r ); // brake_Nonus_GT2_rear
		inv.insertItem( parts:0x00000156r ); // brake_Nonus_GT2_rear
		inv.insertItem( parts:0x0000039Fr ); // swaybar_Nonus_GT2_front
		inv.insertItem( parts:0x000003A0r ); // swaybar_Nonus_GT2_rear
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
