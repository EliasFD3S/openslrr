package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Ishima Enula WRY's factory running gear.
public class kit_Ishima_Enula_WRY_running_gear extends Set
{
	public kit_Ishima_Enula_WRY_running_gear( int id )
	{
		super( id );
		name = "Ishima Enula WRY running gear kit";
		description = "The Ishima Enula WRY's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00004009r ); // WRY_FL_McPherson_strut
		inv.insertItem( parts:0x000040FCr ); // WRY_FR_McPherson_strut
		inv.insertItem( parts:0x000040FDr ); // WRY_RL_trailing_arm
		inv.insertItem( parts:0x000040FEr ); // WRY_RR_trailing_arm
		inv.insertItem( parts:0x000000FDr ); // shock_absorber_Ishima_WRY_front
		inv.insertItem( parts:0x000000FDr ); // shock_absorber_Ishima_WRY_front
		inv.insertItem( parts:0x000000FCr ); // shock_absorber_Ishima_WRY_rear
		inv.insertItem( parts:0x000000FCr ); // shock_absorber_Ishima_WRY_rear
		inv.insertItem( parts:0x000000FEr ); // spring_Ishima_WRY_front
		inv.insertItem( parts:0x000000FEr ); // spring_Ishima_WRY_front
		inv.insertItem( parts:0x000000FFr ); // spring_Ishima_WRY_rear
		inv.insertItem( parts:0x000000FFr ); // spring_Ishima_WRY_rear
		inv.insertItem( parts:0x00000100r ); // brake_Ishima_WRY_front
		inv.insertItem( parts:0x00000100r ); // brake_Ishima_WRY_front
		inv.insertItem( parts:0x00000101r ); // brake_Ishima_WRY_rear
		inv.insertItem( parts:0x00000101r ); // brake_Ishima_WRY_rear
		inv.insertItem( parts:0x00000193r ); // swaybar_Ishima_WRY_front
		inv.insertItem( parts:0x00000194r ); // swaybar_Ishima_WRY_rear
		inv.insertItem( parts.wheels:0x00000370r ); // rim_Star_II_8_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000370r ); // rim_Star_II_8_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000370r ); // rim_Star_II_8_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x00000370r ); // rim_Star_II_8_5_17_ET__30_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DBr ); // tyre_215_50_17_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DBr ); // tyre_215_50_17_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DBr ); // tyre_215_50_17_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003DBr ); // tyre_215_50_17_8_5_LOD_CATALOG_GARAGE
	}
}
