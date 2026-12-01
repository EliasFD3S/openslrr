package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Duhen SunStrip 2.2 DVC.
public class kit_Duhen_SunStrip_2_2_DVC_engine extends Set
{
	public kit_Duhen_SunStrip_2_2_DVC_engine( int id )
	{
		super( id );
		name = "182 HP Duhen SunStrip 2.2 DVC engine kit";
		description = "Every part of the Duhen SunStrip 2.2 DVC's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000000Ar ); // Duhen_D22V_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BBr ); // Duhen_80er_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000B0r ); // Duhen_139er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000008Br ); // Duhen_93er_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BEr ); // Duhen_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000CDr ); // Duhen_D22V_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C0r ); // Duhen_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C1r ); // Duhen_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BAr ); // Duhen_93er_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000111r ); // Duhen_CDVC_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000112r ); // Duhen_CDVC_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C4r ); // Duhen_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000CCr ); // Duhen_D22V_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C7r ); // Duhen_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C6r ); // Duhen_SolarTunnel_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C9r ); // Duhen_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C8r ); // Duhen_SolarWind_exhaust_header
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C8r ); // Duhen_SolarWind_exhaust_header
	}
}
