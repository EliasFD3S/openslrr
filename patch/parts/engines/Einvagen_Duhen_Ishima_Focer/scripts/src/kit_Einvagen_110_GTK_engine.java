package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Einvagen 110 GTK.
public class kit_Einvagen_110_GTK_engine extends Set
{
	public kit_Einvagen_110_GTK_engine( int id )
	{
		super( id );
		name = "151 HP Einvagen 110 GTK engine kit";
		description = "Every part of the Einvagen 110 GTK's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D2r ); // Einvagen_110_GT_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D3r ); // Einvagen_110_GT_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000110r ); // Einvagen_119er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D5r ); // Einvagen_110_GTK_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Ar ); // Einvagen_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D7r ); // Einvagen_110_GTK_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000049r ); // Einvagen_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Ar ); // Einvagen_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D8r ); // Einvagen_110_GT_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DCr ); // Einvagen_110_GT_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DDr ); // Einvagen_110_GT_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Br ); // Einvagen_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DAr ); // Einvagen_110_GTK_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000010Fr ); // Einvagen_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DBr ); // Einvagen_110_GT_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Er ); // Einvagen_PerPro_GTA_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000008r ); // Einvagen_110_GT_exhaust_header
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Br ); // Einvagen_Duhen_Ishima_Focer_european_exhaust_pipe
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000047r ); // Einvagen_GTK_9psi_supercharger
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000053r ); // Einvagen_supercharger_air_out_pipe
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000059r ); // Einvagen_supercharger_drive_belt
	}
}
