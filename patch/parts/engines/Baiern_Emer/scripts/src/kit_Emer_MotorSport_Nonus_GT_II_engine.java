package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Emer MotorSport Nonus GT II.
public class kit_Emer_MotorSport_Nonus_GT_II_engine extends Set
{
	public kit_Emer_MotorSport_Nonus_GT_II_engine( int id )
	{
		super( id );
		name = "478 HP Emer MotorSport Nonus GT II engine kit";
		description = "Every part of the Emer MotorSport Nonus GT II's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Baiern_Emer:0x0000007Fr ); // Emer_MotorSport_GT2_block
		inv.insertItem( parts.engines.Baiern_Emer:0x00000080r ); // Emer_MotorSport_GT2_84er_crankshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x00000093r ); // Emer_Nonus_136er_connecting_rods
		inv.insertItem( parts.engines.Baiern_Emer:0x00000096r ); // Emer_MotorSport_Nonus_GT2_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x0000000Ar ); // Baiern_Devils_6SFi_3_6_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x0000004Er ); // Baiern_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x00000082r ); // Emer_MotorSport_GT2_cylinder_head
		inv.insertItem( parts.engines.Baiern_Emer:0x000000E0r ); // Emer_GT2_exhaust_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x000000E1r ); // Emer_GT2_intake_camshaft
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Br ); // Emer_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Er ); // Emer_MotorSport_GT2_cylinder_head_cover
		inv.insertItem( parts.engines.Baiern_Emer:0x00000088r ); // Emer_camshaft_drive_belt
		inv.insertItem( parts.engines.Baiern_Emer:0x00000092r ); // Emer_MotorSport_GT2_intake_manifold
		inv.insertItem( parts.engines.Baiern_Emer:0x000000DFr ); // Emer_GT_II_fuel_rail
		inv.insertItem( parts.engines.Baiern_Emer:0x0000008Dr ); // Emer_MotorSport_GT2_exhaust_header
		inv.insertItem( parts.engines.Baiern_Emer:0x00000085r ); // Emer_MotorSport_GT2_transmission
		inv.insertItem( parts.engines.Baiern_Emer:0x00000084r ); // Emer_oil_pan
		inv.insertItem( parts.engines.Baiern_Emer:0x00000086r ); // Emer_alternator
		inv.insertItem( parts.engines.Baiern_Emer:0x00000087r ); // Emer_alternator_drive_belt
	}
}
