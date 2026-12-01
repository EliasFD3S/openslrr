package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Emer Nonus Street GT.
public class kit_Emer_Nonus_Street_GT_engine extends Set
{
	public kit_Emer_Nonus_Street_GT_engine( int id )
	{
		super( id );
		name = "210 HP Emer Nonus Street GT engine kit";
		description = "Every part of the Emer Nonus Street GT's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Baiern_Emer:0x0000007Er ); // Emer_StreetGT_block
		inv.insertItem( parts.engines.Baiern_Emer:0x0000007Dr ); // Emer_StreetGT_74er_crankshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000094r ); // Emer_Nonus_146er_connecting_rods
		inv.insertItem( parts.engines.Baiern_Emer:0x00000095r ); // Emer_Nonus_StreetGT_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x0000000Ar ); // Baiern_Devils_6SFi_3_6_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Er ); // Baiern_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x00000081r ); // Emer_StreetGT_cylinder_head
		inv.insertItem( parts.engines.Baiern_Emer:0x00000089r ); // Emer_StreetGT_exhaust_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Ar ); // Emer_StreetGT_intake_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Br ); // Emer_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Fr ); // Emer_StreetGT_cylinder_head_cover
		inv.insertItem( parts.engines.Baiern_Emer:0x00000088r ); // Emer_camshaft_drive_belt
		inv.insertItem( parts.engines.Baiern_Emer:0x00000090r ); // Emer_StreetGT_intake_manifold
		inv.insertItem( parts.engines.Baiern_Emer:0x00000091r ); // Emer_GT_fuel_rail
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Cr ); // Emer_StreetGT_exhaust_header
		inv.insertItem( parts.engines.Baiern_Emer:0x00000083r ); // Emer_StreetGT_transmission
		inv.insertItem( parts.engines.Baiern_Emer:0x00000084r ); // Emer_oil_pan
		inv.insertItem( parts.engines.Baiern_Emer:0x00000086r ); // Emer_alternator
		inv.insertItem( parts.engines.Baiern_Emer:0x00000087r ); // Emer_alternator_drive_belt
	}
}
