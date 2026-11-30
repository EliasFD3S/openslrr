package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Prime DLH 500's factory running gear.
public class kit_Prime_DLH_500_running_gear extends Set
{
	public kit_Prime_DLH_500_running_gear( int id )
	{
		super( id );
		name = "Prime DLH 500 running gear kit";
		description = "The Prime DLH 500's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000209r ); // Prime_FL_McPherson_strut
		inv.insertItem( parts:0x0000020Ar ); // Prime_FR_McPherson_strut
		inv.insertItem( parts:0x0000020Br ); // Prime_RL_trailing_arm
		inv.insertItem( parts:0x0000020Cr ); // Prime_RR_trailing_arm
		inv.insertItem( parts:0x000001BBr ); // shock_absorber_Prime_front
		inv.insertItem( parts:0x000001BBr ); // shock_absorber_Prime_front
		inv.insertItem( parts:0x000001BDr ); // shock_absorber_Prime_rear
		inv.insertItem( parts:0x000001BDr ); // shock_absorber_Prime_rear
		inv.insertItem( parts:0x000001E4r ); // spring_Prime_front
		inv.insertItem( parts:0x000001E4r ); // spring_Prime_front
		inv.insertItem( parts:0x000001E5r ); // spring_Prime_rear
		inv.insertItem( parts:0x000001E5r ); // spring_Prime_rear
		inv.insertItem( parts:0x00000174r ); // brake_Prime_front
		inv.insertItem( parts:0x00000174r ); // brake_Prime_front
		inv.insertItem( parts:0x00000175r ); // brake_Prime_rear
		inv.insertItem( parts:0x00000175r ); // brake_Prime_rear
		inv.insertItem( parts:0x000001A0r ); // swaybar_Prime_front
		inv.insertItem( parts:0x000001A1r ); // swaybar_Prime_rear
		inv.insertItem( parts.wheels:0x000002C2r ); // rim_Prime_DLH_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002C2r ); // rim_Prime_DLH_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002C0r ); // rim_Prime_DLH_10_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002C0r ); // rim_Prime_DLH_10_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E3r ); // tyre_235_45_17_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E3r ); // tyre_235_45_17_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000441r ); // tyre_265_45_17_11_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000441r ); // tyre_265_45_17_11_0_LOD_CATALOG_GARAGE
	}
}
