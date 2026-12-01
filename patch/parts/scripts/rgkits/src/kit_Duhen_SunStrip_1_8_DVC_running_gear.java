package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Duhen SunStrip 1.8 DVC's factory running gear.
public class kit_Duhen_SunStrip_1_8_DVC_running_gear extends Set
{
	public kit_Duhen_SunStrip_1_8_DVC_running_gear( int id )
	{
		super( id );
		name = "Duhen SunStrip 1.8 DVC running gear kit";
		description = "The Duhen SunStrip 1.8 DVC's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00003124r ); // SunStrip_18_FL_McPherson_strut
		inv.insertItem( parts:0x00003163r ); // SunStrip_18_FR_McPherson_strut
		inv.insertItem( parts:0x00003164r ); // SunStrip_18_RL_trailing_arm
		inv.insertItem( parts:0x00003165r ); // SunStrip_18_RR_trailing_arm
		inv.insertItem( parts:0x00000062r ); // shock_absorber_SunStrip_18_front
		inv.insertItem( parts:0x00000062r ); // shock_absorber_SunStrip_18_front
		inv.insertItem( parts:0x00000063r ); // shock_absorber_SunStrip_18_rear
		inv.insertItem( parts:0x00000063r ); // shock_absorber_SunStrip_18_rear
		inv.insertItem( parts:0x00000009r ); // spring_SunStrip_18_front
		inv.insertItem( parts:0x00000009r ); // spring_SunStrip_18_front
		inv.insertItem( parts:0x0000000Er ); // spring_SunStrip_18_rear
		inv.insertItem( parts:0x0000000Er ); // spring_SunStrip_18_rear
		inv.insertItem( parts:0x00000169r ); // brake_SunStrip_18_front
		inv.insertItem( parts:0x00000169r ); // brake_SunStrip_18_front
		inv.insertItem( parts:0x0000016Ar ); // brake_SunStrip_18_rear
		inv.insertItem( parts:0x0000016Ar ); // brake_SunStrip_18_rear
		inv.insertItem( parts:0x0000017Dr ); // swaybar_SunStrip_18_front
		inv.insertItem( parts:0x0000017Er ); // swaybar_SunStrip_18_rear
		inv.insertItem( parts.wheels:0x000003A2r ); // rim_Blossom_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003A2r ); // rim_Blossom_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003A2r ); // rim_Blossom_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003A2r ); // rim_Blossom_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
	}
}
