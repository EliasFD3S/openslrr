package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Duhen SunStrip 1.8 DVC.
public class kit_Duhen_SunStrip_1_8_DVC_engine extends Set
{
	public kit_Duhen_SunStrip_1_8_DVC_engine( int id )
	{
		super( id );
		name = "138 HP Duhen SunStrip 1.8 DVC engine kit";
		description = "Every part of the Duhen SunStrip 1.8 DVC's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000009Br ); // Duhen_D18V_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000083r ); // Duhen_73er_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000087r ); // Duhen_146er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000097r ); // Duhen_88er_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x00000045r ); // Baiern_Kraftwerk_2_5_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BEr ); // Duhen_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BFr ); // Duhen_D15V_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C0r ); // Duhen_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C1r ); // Duhen_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BDr ); // Duhen_88er_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C3r ); // Duhen_DVC_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C2r ); // Duhen_DVC_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C4r ); // Duhen_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000CBr ); // Duhen_D18V_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C7r ); // Duhen_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C6r ); // Duhen_SolarTunnel_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C9r ); // Duhen_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C8r ); // Duhen_SolarWind_exhaust_header
	}
}
