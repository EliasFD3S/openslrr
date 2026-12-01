package java.game.parts.engines.MC_Prime_SuperDuty;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the MC GTLE.
public class kit_MC_GTLE_engine extends Set
{
	public kit_MC_GTLE_engine( int id )
	{
		super( id );
		name = "453 HP MC GTLE engine kit";
		description = "Every part of the MC GTLE's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000001r ); // MC_block
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000105r ); // MC_GTLE_crankshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000100r ); // MC_flywheel
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000103r ); // MC_clutch
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000106r ); // MC_GTLE_connecting_rods
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000102r ); // MC_GTB_pistons
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000009Br ); // SuperDuty_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000095r ); // SuperDuty_oil_pan
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000ADr ); // SuperDuty_500_H4L_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000AFr ); // SuperDuty_500_H4R_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000009Ar ); // SuperDuty_DOHC_camshaft_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BEr ); // SuperDuty_Extra_750_intake_manifold
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000096r ); // SuperDuty_alternator
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000097r ); // SuperDuty_alternator_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000107r ); // MC_GTLE_transmission
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B0r ); // SuperDuty_L_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B3r ); // SuperDuty_L_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B4r ); // SuperDuty_L_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BBr ); // SuperDuty_L_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BDr ); // SuperDuty_L_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B2r ); // SuperDuty_R_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B5r ); // SuperDuty_R_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000B7r ); // SuperDuty_R_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BAr ); // SuperDuty_R_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000BCr ); // SuperDuty_R_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A3r ); // SuperDuty_500_carburetors
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x000000A5r ); // SuperDuty_airbox
	}
}
