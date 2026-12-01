package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Einvagen 110 GTK's factory running gear.
public class kit_Einvagen_110_GTK_running_gear extends Set
{
	public kit_Einvagen_110_GTK_running_gear( int id )
	{
		super( id );
		name = "Einvagen 110 GTK running gear kit";
		description = "The Einvagen 110 GTK's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000137r ); // Einvagen_GTK_FL_McPherson_strut
		inv.insertItem( parts:0x0000012Er ); // Einvagen_GTK_FR_McPherson_strut
		inv.insertItem( parts:0x0000012Cr ); // Einvagen_GTK_RL_trailing_arm
		inv.insertItem( parts:0x0000012Br ); // Einvagen_GTK_RR_trailing_arm
		inv.insertItem( parts:0x0000011Ar ); // shock_absorber_Einvagen_GTK_front
		inv.insertItem( parts:0x0000011Ar ); // shock_absorber_Einvagen_GTK_front
		inv.insertItem( parts:0x00000112r ); // shock_absorber_Einvagen_GTK_rear
		inv.insertItem( parts:0x00000112r ); // shock_absorber_Einvagen_GTK_rear
		inv.insertItem( parts:0x00000122r ); // spring_Einvagen_GTK_front
		inv.insertItem( parts:0x00000122r ); // spring_Einvagen_GTK_front
		inv.insertItem( parts:0x00000121r ); // spring_Einvagen_GTK_rear
		inv.insertItem( parts:0x00000121r ); // spring_Einvagen_GTK_rear
		inv.insertItem( parts:0x0000014Fr ); // brake_Einvagen_GTK_front
		inv.insertItem( parts:0x0000014Fr ); // brake_Einvagen_GTK_front
		inv.insertItem( parts:0x00000141r ); // brake_Einvagen_GTK_rear
		inv.insertItem( parts:0x00000141r ); // brake_Einvagen_GTK_rear
		inv.insertItem( parts:0x00000187r ); // swaybar_Einvagen_GTK_front
		inv.insertItem( parts:0x00000188r ); // swaybar_Einvagen_GTK_rear
		inv.insertItem( parts.wheels:0x000002B6r ); // rim_Einvagen_GT_7_5_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B6r ); // rim_Einvagen_GT_7_5_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B6r ); // rim_Einvagen_GT_7_5_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002B6r ); // rim_Einvagen_GT_7_5_16_ET_20_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D7r ); // tyre_215_45_16_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D7r ); // tyre_215_45_16_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D7r ); // tyre_215_45_16_8_5_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D7r ); // tyre_215_45_16_8_5_LOD_CATALOG_GARAGE
	}
}
