package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the Baiern CoupeSport's factory running gear.
public class kit_Baiern_CoupeSport_running_gear extends Set
{
	public kit_Baiern_CoupeSport_running_gear( int id )
	{
		super( id );
		name = "Baiern CoupeSport running gear kit";
		description = "The Baiern CoupeSport's factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts:0x000000F8r ); // Baiern_CS_FL_McPherson_strut
		inv.insertItem( parts:0x000000F9r ); // Baiern_CS_FR_McPherson_strut
		inv.insertItem( parts:0x000000FAr ); // Baiern_CS_RL_trailing_arm
		inv.insertItem( parts:0x00000109r ); // Baiern_CS_RR_trailing_arm
		inv.insertItem( parts:0x000000FDr ); // shock_absorber_Ishima_WRY_front
		inv.insertItem( parts:0x000000FDr ); // shock_absorber_Ishima_WRY_front
		inv.insertItem( parts:0x000000FCr ); // shock_absorber_Ishima_WRY_rear
		inv.insertItem( parts:0x000000FCr ); // shock_absorber_Ishima_WRY_rear
		inv.insertItem( parts:0x000000EEr ); // spring_Baiern_CS_front
		inv.insertItem( parts:0x000000EEr ); // spring_Baiern_CS_front
		inv.insertItem( parts:0x000000EFr ); // spring_Baiern_CS_rear
		inv.insertItem( parts:0x000000EFr ); // spring_Baiern_CS_rear
		inv.insertItem( parts:0x000000D6r ); // brake_Baiern_CS_front
		inv.insertItem( parts:0x000000D6r ); // brake_Baiern_CS_front
		inv.insertItem( parts:0x000000D7r ); // brake_Baiern_CS_rear
		inv.insertItem( parts:0x000000D7r ); // brake_Baiern_CS_rear
		inv.insertItem( parts:0x00000219r ); // swaybar_Baiern_CS_front
		inv.insertItem( parts:0x0000021Ar ); // swaybar_Baiern_CS_rear
		inv.insertItem( parts.wheels:0x0000029Cr ); // rim_DevilSport_5_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000029Cr ); // rim_DevilSport_5_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000029Cr ); // rim_DevilSport_5_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x0000029Cr ); // rim_DevilSport_5_8_0_17_ET_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
		inv.insertItem( parts.wheels:0x000003D3r ); // tyre_205_55_17_8_0_LOD_CATALOG_GARAGE
	}
}
