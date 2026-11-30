package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Baiern CoupeSport GT III.
public class kit_Baiern_CoupeSport_GT_III_engine extends Set
{
	public kit_Baiern_CoupeSport_GT_III_engine( int id )
	{
		super( id );
		name = "387 HP Baiern CoupeSport GT III engine kit";
		description = "Every part of the Baiern CoupeSport GT III's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Baiern_Emer:0x00000052r ); // Baiern_Devils_6SFi_3_6_block
		inv.insertItem( parts.engines.Baiern_Emer:0x00000044r ); // Baiern_88er_crankshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000056r ); // Baiern_Devils_6SFi_connecting_rods
		inv.insertItem( parts.engines.Baiern_Emer:0x00000057r ); // Baiern_Devils_6SFi_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x0000000Ar ); // Baiern_Devils_6SFi_3_6_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Er ); // Baiern_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x00000042r ); // Baiern_Devils_6SFi_cylinder_head
		inv.insertItem( parts.engines.Baiern_Emer:0x00000099r ); // Baiern_GT_III_exhaust_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x0000009Ar ); // Baiern_GT_III_intake_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000058r ); // Baiern_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x000000BBr ); // Baiern_GT_III_cylinder_head_cover
		inv.insertItem( parts.engines.Baiern_Emer:0x00000047r ); // Baiern_camshaft_drive_belt
		inv.insertItem( parts.engines.Baiern_Emer:0x00000097r ); // Baiern_GT_III_intake_manifold
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Br ); // Baiern_Kraftwerk_2_5_fuel_rail
		inv.insertItem( parts.engines.Baiern_Emer:0x00000098r ); // Baiern_GT_III_exhaust_header
		inv.insertItem( parts.engines.Baiern_Emer:0x0000000Br ); // Baiern_Devils_RaceMan6_transmission
		inv.insertItem( parts.engines.Baiern_Emer:0x00000049r ); // Baiern_oil_pan
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Dr ); // Baiern_alternator
		inv.insertItem( parts.engines.Baiern_Emer:0x00000048r ); // Baiern_alternator_drive_belt
	}
}
