package java.game.parts.engines.MC_Prime_SuperDuty;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Hauler's SuperDuty Extra 750.
public class kit_Hauler_s_SuperDuty_Extra_750_engine extends Set
{
	public kit_Hauler_s_SuperDuty_Extra_750_engine( int id )
	{
		super( id );
		name = "528 HP Hauler's SuperDuty Extra 750 engine kit";
		description = "Every part of the Hauler's SuperDuty Extra 750's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000000Ar ); // SuperDuty_5_4_block
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000000Br ); // SuperDuty_5_4_crankshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A6r ); // SuperDuty_500_flywheel
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A7r ); // SuperDuty_500_clutch
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A8r ); // SuperDuty_500_connecting_rods
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000AAr ); // SuperDuty_500_pistons
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000088r ); // MC_Prime_SuperDuty_supercharger_driver_pulley
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000009Br ); // SuperDuty_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000095r ); // SuperDuty_oil_pan
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000ADr ); // SuperDuty_500_H4L_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B0r ); // SuperDuty_L_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B3r ); // SuperDuty_L_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B4r ); // SuperDuty_L_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BBr ); // SuperDuty_L_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BDr ); // SuperDuty_L_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000AFr ); // SuperDuty_500_H4R_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B2r ); // SuperDuty_R_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B5r ); // SuperDuty_R_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B7r ); // SuperDuty_R_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BAr ); // SuperDuty_R_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BCr ); // SuperDuty_R_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000009Ar ); // SuperDuty_DOHC_camshaft_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BEr ); // SuperDuty_Extra_750_intake_manifold
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B8r ); // SuperDuty_E750_supercharger
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000087r ); // MC_Prime_SuperDuty_roots_type_supercharger_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A3r ); // SuperDuty_500_carburetors
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A5r ); // SuperDuty_airbox
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000096r ); // SuperDuty_alternator
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000097r ); // SuperDuty_alternator_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000099r ); // SuperDuty_Extra_750_transmission
	}
}
