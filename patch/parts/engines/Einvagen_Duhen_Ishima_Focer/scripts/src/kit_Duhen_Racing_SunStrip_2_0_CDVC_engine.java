package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the Duhen Racing SunStrip 2.0 CDVC.
public class kit_Duhen_Racing_SunStrip_2_0_CDVC_engine extends Set
{
	public kit_Duhen_Racing_SunStrip_2_0_CDVC_engine( int id )
	{
		super( id );
		name = "260 HP Duhen Racing SunStrip 2.0 CDVC engine kit";
		description = "Every part of the Duhen Racing SunStrip 2.0 CDVC's stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}

	public void build( Inventory inv )
	{
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000000Ar ); // Duhen_D22V_block
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000083r ); // Duhen_73er_crankshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000087r ); // Duhen_146er_connecting_rods
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000008Br ); // Duhen_93er_HC_pistons
		inv.insertItem( parts.engines.Baiern_Emer:0x0000000Ar ); // Baiern_Devils_6SFi_3_6_flywheel
		inv.insertItem( parts.engines.Baiern_Emer:0x00000043r ); // Baiern_Kraftwerk_clutch
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BEr ); // Duhen_crankshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000CAr ); // Duhen_D20CV_transmission
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000061r ); // Duhen_D20CV_transmission_RWD_extension
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C0r ); // Duhen_oil_pan
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C1r ); // Duhen_alternator
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000BAr ); // Duhen_93er_cylinder_head
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000111r ); // Duhen_CDVC_exhaust_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000112r ); // Duhen_CDVC_intake_camshaft
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C4r ); // Duhen_camshaft_bearing_bridge
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000CEr ); // Duhen_D20CV_cylinder_head_cover
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C7r ); // Duhen_camshaft_drive_belt
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C6r ); // Duhen_SolarTunnel_intake_manifold
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C9r ); // Duhen_fuel_rail
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000C8r ); // Duhen_SolarWind_exhaust_header
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000113r ); // Duhen_Racing_BoostMaster_turbocharger
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000001AFr ); // SL_Tuners_FMIC_FWD_intercooler
		inv.insertItem( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000055r ); // Einvagen_Duhen_Ishima_Focer_turbocharger_exhaust_pipe
	}
}
