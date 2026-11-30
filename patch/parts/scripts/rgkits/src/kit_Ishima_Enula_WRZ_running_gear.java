package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Ishima Enula WRZ's factory running gear.
public class kit_Ishima_Enula_WRZ_running_gear extends Set
{
	public kit_Ishima_Enula_WRZ_running_gear( int id )
	{
		super( id );
		name = "Ishima Enula WRZ running gear kit";
		description = "The Ishima Enula WRZ's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000040FFr ); // WRZ_FL_McPherson_strut
		inv.insertItem( parts:0x00004189r ); // WRZ_FR_McPherson_strut
		inv.insertItem( parts:0x00004192r ); // WRZ_RL_trailing_arm
		inv.insertItem( parts:0x00004193r ); // WRZ_RR_trailing_arm
		inv.insertItem( parts:0x00000154r ); // shock_absorber_Ishima_WRZ_front
		inv.insertItem( parts:0x00000154r ); // shock_absorber_Ishima_WRZ_front
		inv.insertItem( parts:0x0000015Ar ); // shock_absorber_Ishima_WRZ_rear
		inv.insertItem( parts:0x0000015Ar ); // shock_absorber_Ishima_WRZ_rear
		inv.insertItem( parts:0x0000015Br ); // spring_Ishima_WRZ_front
		inv.insertItem( parts:0x0000015Br ); // spring_Ishima_WRZ_front
		inv.insertItem( parts:0x0000015Cr ); // spring_Ishima_WRZ_rear
		inv.insertItem( parts:0x0000015Cr ); // spring_Ishima_WRZ_rear
		inv.insertItem( parts:0x0000015Fr ); // brake_Ishima_WRZ_front
		inv.insertItem( parts:0x0000015Fr ); // brake_Ishima_WRZ_front
		inv.insertItem( parts:0x00000160r ); // brake_Ishima_WRZ_rear
		inv.insertItem( parts:0x00000160r ); // brake_Ishima_WRZ_rear
		inv.insertItem( parts:0x00000195r ); // swaybar_Ishima_WRZ_front
		inv.insertItem( parts:0x00000196r ); // swaybar_Ishima_WRZ_rear
		inv.insertItem( parts.wheels:0x00000378r ); // rim_Star_II_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000378r ); // rim_Star_II_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000378r ); // rim_Star_II_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000378r ); // rim_Star_II_9_0_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DDr ); // tyre_225_45_17_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DDr ); // tyre_225_45_17_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DDr ); // tyre_225_45_17_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DDr ); // tyre_225_45_17_9_0_LOD_CATALOG_GARAGE
	}
}
