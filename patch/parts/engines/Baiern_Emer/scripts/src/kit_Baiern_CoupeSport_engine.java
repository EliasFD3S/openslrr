package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Baiern CoupeSport.
public class kit_Baiern_CoupeSport_engine extends Set
{
	public kit_Baiern_CoupeSport_engine( int id )
	{
		super( id );
		name = "192 HP Baiern CoupeSport engine kit";
		description = "Every part of the Baiern CoupeSport's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Baiern_Emer:0x00000041r ); // Baiern_Kraftwerk_2_5_block
		inv.insertItem( parts.engines.Baiern_Emer:0x00000053r ); // Baiern_90er_crankshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000055r ); // Baiern_Kraftwerk_2_5_connecting_rods
		inv.insertItem( parts.engines.Baiern_Emer:0x00000054r ); // Baiern_Kraftwerk_2_5_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Er ); // Baiern_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x00000050r ); // Baiern_Kraftwerk_2_5_cylinder_head
		inv.insertItem( parts.engines.Baiern_Emer:0x00000059r ); // Baiern_Kraftwerk_2_5_exhaust_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x0000005Ar ); // Baiern_Kraftwerk_2_5_intake_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000058r ); // Baiern_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Fr ); // Baiern_Kraftwerk_2_5_cylinder_head_cover
		inv.insertItem( parts.engines.Baiern_Emer:0x00000047r ); // Baiern_camshaft_drive_belt
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Ar ); // Baiern_Kraftwerk_2_5_intake_manifold
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Br ); // Baiern_Kraftwerk_2_5_fuel_rail
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Cr ); // Baiern_Kraftwerk_2_5_exhaust_header
		inv.insertItem( parts.engines.Baiern_Emer:0x00000046r ); // Baiern_Tourist_transmission
		inv.insertItem( parts.engines.Baiern_Emer:0x00000049r ); // Baiern_oil_pan
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Dr ); // Baiern_alternator
		inv.insertItem( parts.engines.Baiern_Emer:0x00000048r ); // Baiern_alternator_drive_belt
	}
}
