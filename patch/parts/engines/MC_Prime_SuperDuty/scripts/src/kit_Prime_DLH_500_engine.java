package java.game.parts.engines.MC_Prime_SuperDuty;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Prime DLH 500.
public class kit_Prime_DLH_500_engine extends Set
{
	public kit_Prime_DLH_500_engine( int id )
	{
		super( id );
		name = "333 HP Prime DLH 500 engine kit";
		description = "Every part of the Prime DLH 500's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000003Fr ); // MC_Prime_SuperDuty_104er_engine_block
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000003Er ); // MC_Prime_SuperDuty_103er_crankshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000083r ); // MC_Prime_SuperDuty_flywheel
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000084r ); // MC_Prime_SuperDuty_clutch
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000055r ); // MC_Prime_SuperDuty_104x103er_connecting_rods
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000056r ); // MC_Prime_SuperDuty_104x103er_HC_pistons
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000004Ar ); // MC_Prime_SuperDuty_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000048r ); // MC_Prime_SuperDuty_oil_pan
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000040r ); // MC_Prime_SuperDuty_L_DOHC_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000046r ); // MC_Prime_SuperDuty_L_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000004Dr ); // MC_Prime_SuperDuty_L_DOHC_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000004Er ); // MC_Prime_SuperDuty_L_DOHC_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000004Fr ); // MC_Prime_SuperDuty_L_DOHC_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000042r ); // MC_Prime_SuperDuty_L_DOHC_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000041r ); // MC_Prime_SuperDuty_R_DOHC_cylinder_head
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000045r ); // MC_Prime_SuperDuty_R_exhaust_header
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000050r ); // MC_Prime_SuperDuty_R_DOHC_intake_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000051r ); // MC_Prime_SuperDuty_R_DOHC_exhaust_camshaft
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000052r ); // MC_Prime_SuperDuty_R_DOHC_camshaft_bearing_bridge
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000044r ); // MC_Prime_SuperDuty_R_DOHC_cylinder_head_cover
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000043r ); // MC_Prime_SuperDuty_DOHC_camshaft_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000004Br ); // MC_Prime_SuperDuty_intake_manifold_converter
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000008Ar ); // MC_Prime_SuperDuty_2x4_barrel_intake_manifold
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x0000008Br ); // MC_Prime_SuperDuty_2x4_barrel_carburetors
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000086r ); // MC_Prime_SuperDuty_oval_air_filter
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000047r ); // MC_Prime_SuperDuty_alternator
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000049r ); // MC_Prime_SuperDuty_alternator_drive_belt
		inv.insertItem( parts.engines.MC_Prime_SuperDuty:0x00000089r ); // MC_Prime_SuperDuty_transmission
	}
}
