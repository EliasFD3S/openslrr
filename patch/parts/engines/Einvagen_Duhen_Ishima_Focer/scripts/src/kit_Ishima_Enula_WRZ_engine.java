package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Ishima Enula WRZ.
public class kit_Ishima_Enula_WRZ_engine extends Set
{
	public kit_Ishima_Enula_WRZ_engine( int id )
	{
		super( id );
		name = "217 HP Ishima Enula WRZ engine kit";
		description = "Every part of the Ishima Enula WRZ's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DFr ); // Ishima_IshiBox_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DEr ); // Ishima_75er_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E4r ); // Ishima_146er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E5r ); // Ishima_93er_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E8r ); // Ishima_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E1r ); // Faktun_Group_Tran6_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E2r ); // Faktun_Group_Tran6_transmission_RWD_extension
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E6r ); // Ishima_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E7r ); // Ishima_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E9r ); // Ishima_WR_head_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000EAr ); // Ishima_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000EBr ); // Ishima_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000ECr ); // Ishima_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000EEr ); // Ishima_WRZ_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F0r ); // Ishima_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F1r ); // Ishima_TunnelFold_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F3r ); // Ishima_FN_rail_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F2r ); // Ishima_EX_head_exhaust_header
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000048r ); // Ishima_WRZ_turbocharger
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000001B1r ); // Factory_I4_intercooler
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000055r ); // Einvagen_Duhen_Ishima_Focer_turbocharger_exhaust_pipe
	}
}
