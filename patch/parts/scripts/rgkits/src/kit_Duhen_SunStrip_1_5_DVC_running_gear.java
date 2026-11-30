package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Duhen SunStrip 1.5 DVC's factory running gear.
public class kit_Duhen_SunStrip_1_5_DVC_running_gear extends Set
{
	public kit_Duhen_SunStrip_1_5_DVC_running_gear( int id )
	{
		super( id );
		name = "Duhen SunStrip 1.5 DVC running gear kit";
		description = "The Duhen SunStrip 1.5 DVC's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000030FCr ); // SunStrip_15_FL_McPherson_strut
		inv.insertItem( parts:0x00003147r ); // SunStrip_15_FR_McPherson_strut
		inv.insertItem( parts:0x0000314Ar ); // SunStrip_15_RL_trailing_arm
		inv.insertItem( parts:0x0000315Dr ); // SunStrip_15_RR_trailing_arm
		inv.insertItem( parts:0x0000005Fr ); // shock_absorber_SunStrip_15_front
		inv.insertItem( parts:0x0000005Fr ); // shock_absorber_SunStrip_15_front
		inv.insertItem( parts:0x00000061r ); // shock_absorber_SunStrip_15_rear
		inv.insertItem( parts:0x00000061r ); // shock_absorber_SunStrip_15_rear
		inv.insertItem( parts:0x00000002r ); // spring_SunStrip_15_front
		inv.insertItem( parts:0x00000002r ); // spring_SunStrip_15_front
		inv.insertItem( parts:0x00000005r ); // spring_SunStrip_15_rear
		inv.insertItem( parts:0x00000005r ); // spring_SunStrip_15_rear
		inv.insertItem( parts:0x00000167r ); // brake_SunStrip_15_front
		inv.insertItem( parts:0x00000167r ); // brake_SunStrip_15_front
		inv.insertItem( parts:0x00000168r ); // brake_SunStrip_15_rear
		inv.insertItem( parts:0x00000168r ); // brake_SunStrip_15_rear
		inv.insertItem( parts:0x000041FFr ); // swaybar_SunStrip_15_front
		inv.insertItem( parts:0x0000017Cr ); // swaybar_SunStrip_15_rear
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
