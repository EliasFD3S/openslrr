package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Duhen SunStrip 2.2 DVC's factory running gear.
public class kit_Duhen_SunStrip_2_2_DVC_running_gear extends Set
{
	public kit_Duhen_SunStrip_2_2_DVC_running_gear( int id )
	{
		super( id );
		name = "Duhen SunStrip 2.2 DVC running gear kit";
		description = "The Duhen SunStrip 2.2 DVC's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00003166r ); // SunStrip_22_FL_McPherson_strut
		inv.insertItem( parts:0x00003167r ); // SunStrip_22_FR_McPherson_strut
		inv.insertItem( parts:0x00003168r ); // SunStrip_22_RL_trailing_arm
		inv.insertItem( parts:0x00003169r ); // SunStrip_22_RR_trailing_arm
		inv.insertItem( parts:0x00000069r ); // shock_absorber_SunStrip_22_front
		inv.insertItem( parts:0x00000069r ); // shock_absorber_SunStrip_22_front
		inv.insertItem( parts:0x0000006Ar ); // shock_absorber_SunStrip_22_rear
		inv.insertItem( parts:0x0000006Ar ); // shock_absorber_SunStrip_22_rear
		inv.insertItem( parts:0x0000000Fr ); // spring_SunStrip_22_front
		inv.insertItem( parts:0x0000000Fr ); // spring_SunStrip_22_front
		inv.insertItem( parts:0x00000011r ); // spring_SunStrip_22_rear
		inv.insertItem( parts:0x00000011r ); // spring_SunStrip_22_rear
		inv.insertItem( parts:0x0000016Br ); // brake_SunStrip_22_front
		inv.insertItem( parts:0x0000016Br ); // brake_SunStrip_22_front
		inv.insertItem( parts:0x0000016Cr ); // brake_SunStrip_22_rear
		inv.insertItem( parts:0x0000016Cr ); // brake_SunStrip_22_rear
		inv.insertItem( parts:0x0000017Fr ); // swaybar_SunStrip_22_front
		inv.insertItem( parts:0x00000180r ); // swaybar_SunStrip_22_rear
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
