package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Einvagen 140 GTA's factory running gear.
public class kit_Einvagen_140_GTA_running_gear extends Set
{
	public kit_Einvagen_140_GTA_running_gear( int id )
	{
		super( id );
		name = "Einvagen 140 GTA running gear kit";
		description = "The Einvagen 140 GTA's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x0000012Ar ); // Einvagen_GTA_FL_McPherson_strut
		inv.insertItem( parts:0x00000128r ); // Einvagen_GTA_FR_McPherson_strut
		inv.insertItem( parts:0x00000127r ); // Einvagen_GTA_RL_trailing_arm
		inv.insertItem( parts:0x00000126r ); // Einvagen_GTA_RR_trailing_arm
		inv.insertItem( parts:0x00000111r ); // shock_absorber_Einvagen_GTA_front
		inv.insertItem( parts:0x00000111r ); // shock_absorber_Einvagen_GTA_front
		inv.insertItem( parts:0x00000110r ); // shock_absorber_Einvagen_GTA_rear
		inv.insertItem( parts:0x00000110r ); // shock_absorber_Einvagen_GTA_rear
		inv.insertItem( parts:0x00000120r ); // spring_Einvagen_GTA_front
		inv.insertItem( parts:0x00000120r ); // spring_Einvagen_GTA_front
		inv.insertItem( parts:0x0000011Fr ); // spring_Einvagen_GTA_rear
		inv.insertItem( parts:0x0000011Fr ); // spring_Einvagen_GTA_rear
		inv.insertItem( parts:0x00000140r ); // brake_Einvagen_GTA_front
		inv.insertItem( parts:0x00000140r ); // brake_Einvagen_GTA_front
		inv.insertItem( parts:0x0000013Dr ); // brake_Einvagen_GTA_rear
		inv.insertItem( parts:0x0000013Dr ); // brake_Einvagen_GTA_rear
		inv.insertItem( parts:0x00000189r ); // swaybar_Einvagen_GTA_front
		inv.insertItem( parts:0x0000018Ar ); // swaybar_Einvagen_GTA_rear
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
