package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Shimutshibu Focer RC 300's factory running gear.
public class kit_Shimutshibu_Focer_RC_300_running_gear extends Set
{
	public kit_Shimutshibu_Focer_RC_300_running_gear( int id )
	{
		super( id );
		name = "Shimutshibu Focer RC 300 running gear kit";
		description = "The Shimutshibu Focer RC 300's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x00000211r ); // Focer_300_FL_McPherson_strut
		inv.insertItem( parts:0x00000212r ); // Focer_300_FR_McPherson_strut
		inv.insertItem( parts:0x00000213r ); // Focer_300_RL_trailing_arm
		inv.insertItem( parts:0x00000214r ); // Focer_300_RR_trailing_arm
		inv.insertItem( parts:0x000001C6r ); // shock_absorber_Focer_300_front
		inv.insertItem( parts:0x000001C6r ); // shock_absorber_Focer_300_front
		inv.insertItem( parts:0x000001D3r ); // shock_absorber_Focer_300_rear
		inv.insertItem( parts:0x000001D3r ); // shock_absorber_Focer_300_rear
		inv.insertItem( parts:0x000001E8r ); // spring_Focer_300_front
		inv.insertItem( parts:0x000001E8r ); // spring_Focer_300_front
		inv.insertItem( parts:0x000001E9r ); // spring_Focer_300_rear
		inv.insertItem( parts:0x000001E9r ); // spring_Focer_300_rear
		inv.insertItem( parts:0x00000178r ); // brake_Focer_300_front
		inv.insertItem( parts:0x00000178r ); // brake_Focer_300_front
		inv.insertItem( parts:0x00000179r ); // brake_Focer_300_rear
		inv.insertItem( parts:0x00000179r ); // brake_Focer_300_rear
		inv.insertItem( parts:0x000001A4r ); // swaybar_Focer_300_front
		inv.insertItem( parts:0x000001A6r ); // swaybar_Focer_300_rear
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
