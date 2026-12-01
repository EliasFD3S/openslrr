package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Emer Nonus Street GT's factory running gear.
public class kit_Emer_Nonus_Street_GT_running_gear extends Set
{
	public kit_Emer_Nonus_Street_GT_running_gear( int id )
	{
		super( id );
		name = "Emer Nonus Street GT running gear kit";
		description = "The Emer Nonus Street GT's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000001ECr ); // Nonus_SGT_FL_McPherson_strut
		inv.insertItem( parts:0x000001EDr ); // Nonus_SGT_FR_McPherson_strut
		inv.insertItem( parts:0x000001EEr ); // Nonus_SGT_RL_trailing_arm
		inv.insertItem( parts:0x000001EFr ); // Nonus_SGT_RR_trailing_arm
		inv.insertItem( parts:0x000001AAr ); // shock_absorber_Nonus_SGT_front
		inv.insertItem( parts:0x000001AAr ); // shock_absorber_Nonus_SGT_front
		inv.insertItem( parts:0x000001ACr ); // shock_absorber_Nonus_SGT_rear
		inv.insertItem( parts:0x000001ACr ); // shock_absorber_Nonus_SGT_rear
		inv.insertItem( parts:0x000001D6r ); // spring_Nonus_SGT_front
		inv.insertItem( parts:0x000001D6r ); // spring_Nonus_SGT_front
		inv.insertItem( parts:0x000001D7r ); // spring_Nonus_SGT_rear
		inv.insertItem( parts:0x000001D7r ); // spring_Nonus_SGT_rear
		inv.insertItem( parts:0x00000152r ); // brake_Nonus_SGT_front
		inv.insertItem( parts:0x00000152r ); // brake_Nonus_SGT_front
		inv.insertItem( parts:0x00000153r ); // brake_Nonus_SGT_rear
		inv.insertItem( parts:0x00000153r ); // brake_Nonus_SGT_rear
		inv.insertItem( parts:0x0000018Br ); // swaybar_Nonus_SGT_front
		inv.insertItem( parts:0x0000018Cr ); // swaybar_Nonus_SGT_rear
		inv.insertItem( parts.wheels:0x000002A8r ); // rim_DevilSport_5_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002A8r ); // rim_DevilSport_5_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002A8r ); // rim_DevilSport_5_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000002A8r ); // rim_DevilSport_5_9_0_19_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003E5r ); // tyre_235_45_19_9_0_LOD_CATALOG_GARAGE
	}
}
