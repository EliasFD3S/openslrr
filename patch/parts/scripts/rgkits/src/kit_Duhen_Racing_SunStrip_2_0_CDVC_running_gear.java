package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Duhen Racing SunStrip 2.0 CDVC's factory running gear.
public class kit_Duhen_Racing_SunStrip_2_0_CDVC_running_gear extends Set
{
	public kit_Duhen_Racing_SunStrip_2_0_CDVC_running_gear( int id )
	{
		super( id );
		name = "Duhen Racing SunStrip 2.0 CDVC running gear kit";
		description = "The Duhen Racing SunStrip 2.0 CDVC's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000316Ar ); // SunStrip_20_FL_McPherson_strut
		inv.insertItem( parts:0x0000316Br ); // SunStrip_20_FR_McPherson_strut
		inv.insertItem( parts:0x0000316Cr ); // SunStrip_20_RL_trailing_arm
		inv.insertItem( parts:0x0000316Dr ); // SunStrip_20_RR_trailing_arm
		inv.insertItem( parts:0x0000006Br ); // shock_absorber_SunStrip_20_front
		inv.insertItem( parts:0x0000006Br ); // shock_absorber_SunStrip_20_front
		inv.insertItem( parts:0x0000006Cr ); // shock_absorber_SunStrip_20_rear
		inv.insertItem( parts:0x0000006Cr ); // shock_absorber_SunStrip_20_rear
		inv.insertItem( parts:0x00000015r ); // spring_SunStrip_20_front
		inv.insertItem( parts:0x00000015r ); // spring_SunStrip_20_front
		inv.insertItem( parts:0x0000005Dr ); // spring_SunStrip_20_rear
		inv.insertItem( parts:0x0000005Dr ); // spring_SunStrip_20_rear
		inv.insertItem( parts:0x0000016Dr ); // brake_SunStrip_20_front
		inv.insertItem( parts:0x0000016Dr ); // brake_SunStrip_20_front
		inv.insertItem( parts:0x0000016Er ); // brake_SunStrip_20_rear
		inv.insertItem( parts:0x0000016Er ); // brake_SunStrip_20_rear
		inv.insertItem( parts:0x00000182r ); // swaybar_SunStrip_20_front
		inv.insertItem( parts:0x00000184r ); // swaybar_SunStrip_20_rear
		inv.insertItem( parts.wheels:0x000003B0r ); // rim_Blossom_9_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003B0r ); // rim_Blossom_9_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003B0r ); // rim_Blossom_9_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003B0r ); // rim_Blossom_9_5_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000404r ); // tyre_255_25_19_11_0_LOD_CATALOG_GARAGE
	}
}
