package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Shimutshibu Focer RC 200's factory running gear.
public class kit_Shimutshibu_Focer_RC_200_running_gear extends Set
{
	public kit_Shimutshibu_Focer_RC_200_running_gear( int id )
	{
		super( id );
		name = "Shimutshibu Focer RC 200 running gear kit";
		description = "The Shimutshibu Focer RC 200's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000020Dr ); // Focer_200_FL_McPherson_strut
		inv.insertItem( parts:0x0000020Er ); // Focer_200_FR_McPherson_strut
		inv.insertItem( parts:0x0000020Fr ); // Focer_200_RL_trailing_arm
		inv.insertItem( parts:0x00000210r ); // Focer_200_RR_trailing_arm
		inv.insertItem( parts:0x000001BEr ); // shock_absorber_Focer_200_front
		inv.insertItem( parts:0x000001BEr ); // shock_absorber_Focer_200_front
		inv.insertItem( parts:0x000001C0r ); // shock_absorber_Focer_200_rear
		inv.insertItem( parts:0x000001C0r ); // shock_absorber_Focer_200_rear
		inv.insertItem( parts:0x000001E6r ); // spring_Focer_200_front
		inv.insertItem( parts:0x000001E6r ); // spring_Focer_200_front
		inv.insertItem( parts:0x000001E7r ); // spring_Focer_200_rear
		inv.insertItem( parts:0x000001E7r ); // spring_Focer_200_rear
		inv.insertItem( parts:0x00000176r ); // brake_Focer_200_front
		inv.insertItem( parts:0x00000176r ); // brake_Focer_200_front
		inv.insertItem( parts:0x00000177r ); // brake_Focer_200_rear
		inv.insertItem( parts:0x00000177r ); // brake_Focer_200_rear
		inv.insertItem( parts:0x000001A2r ); // swaybar_Focer_200_front
		inv.insertItem( parts:0x000001A3r ); // swaybar_Focer_200_rear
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
