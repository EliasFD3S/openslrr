package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Einvagen 140 GTA.
public class kit_Einvagen_140_GTA_engine extends Set
{
	public kit_Einvagen_140_GTA_engine( int id )
	{
		super( id );
		name = "171 HP Einvagen 140 GTA engine kit";
		description = "Every part of the Einvagen 140 GTA's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Fr ); // Einvagen_PerPro_GTA_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Dr ); // Einvagen_PerPro_GTA_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Er ); // Einvagen_129er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Cr ); // Einvagen_PerPro_GTA_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Ar ); // Einvagen_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000057r ); // Einvagen_PerPro_GTA_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000062r ); // Einvagen_PerPro_GTA_transmission_RWD_extension
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000049r ); // Einvagen_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Ar ); // Einvagen_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Cr ); // Einvagen_PerPro_GTA_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Fr ); // Einvagen_PerPro_GTA_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000060r ); // Einvagen_PerPro_GTA_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Br ); // Einvagen_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000050r ); // Einvagen_PerPro_GTA_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000051r ); // Einvagen_PerPro_GTA_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Dr ); // Einvagen_PerPro_GTA_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Er ); // Einvagen_PerPro_GTA_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000058r ); // Einvagen_PerPro_GTA_exhaust_header
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Br ); // Einvagen_Duhen_Ishima_Focer_european_exhaust_pipe
	}
}
