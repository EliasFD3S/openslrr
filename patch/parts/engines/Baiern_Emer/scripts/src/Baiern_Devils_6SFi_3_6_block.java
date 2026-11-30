package java.game.parts.engines.Baiern_Emer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.block.block_inline.*;
import java.game.cars.*;


public class Baiern_Devils_6SFi_3_6_block extends Block_Inline_OHC
{
	public Baiern_Devils_6SFi_3_6_block( int id )
	{
		super( id );
		name = "Baiern Devils 6SFi 3.6 block";
		description = "DevilSport models use this block as the base of their engines. \n As these blocks are mechanically 100% compatible with the Baiern Kraftwerk 2.5 engine block, these can replace the stock blocks in all Baiern models and also all compatible with those. \n It's bored to 93.0 mm (3.66 inch) and support a maximum stroke of 95.0 mm (3.74 inch).";

		value = tHUF2USD(190);
		brand_new_prestige_value = 76.64;
		setMaxWear(kmToMaxWear(420000.0));

		bore = 93.0;

		crankshaft_slot_ID = 33;
		crankshaft_bearing_slot_ID = 41;
		cylinder_head_slot_ID = 19;
		transmission_slot_ID = 35;
		oil_pan_slot_ID = 31;

		cylinder_length_from_top = 177.44;
		crank_center_to_cylinder_top = 222.23;

		rpm_idle = 1000.0;
		time_spark_min	= sparkAngleTo4cycleTime(318.0);
		time_spark_inc	= sparkAngleTo4cycleTime(340.0)-time_spark_min;
		time_spark_RPM0	= 3250;
		time_spark_RPM1	= 6250;
		RPM_limit	= 7600;

		cylinders	= 6;

		check4warnings();
	}

	public void updatevariables()
	{
		super.updatevariables();

		if (the_car)
		{
			// OpenSLRR #538: EngineSounds loops (scripts/gen_i6_v8_sound_tables.py).
			the_car.starter_torque = 40.0;

			SfxTable tab;
			if (tab = the_car.getSfxTable(0))
			{
				tab.clear();
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E3r), 765.0, 0.0, 1377.0, 0.50, 0.12, 0.0, 1.0, 0);
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E4r), 5440.0, 918.0, RPM_limit+1000.0, 0.25, 0.95, 0.0, 1.0, 1);
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E7r), 4340.0, 918.0, RPM_limit+1000.0, 0.25, 0.95, 0.0, 1.0, 2);
			}

			if (tab = the_car.getSfxTable(1))
			{
				tab.clear();
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E3r), 765.0, 0.0, 1454.0, 0.55, 0.15, 0.0, 1.0, 0);
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E5r), 3430.0, 918.0, RPM_limit+1000.0, 0.20, 0.60, 0.0, 1.0, 1);
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E8r), 4340.0, 918.0, RPM_limit+1000.0, 0.20, 0.60, 0.0, 1.0, 2);
			}

			if (tab = the_car.getSfxTable(2))
			{
				tab.clear();
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E6r), 3930.0, 600.0, RPM_limit+1000.0, 0.35, 0.80, 0.0, 1.0, 1);
				tab.addItemLoad(new ResourceRef(parts.engines.Baiern_Emer:0x000000E9r), 3950.0, 600.0, RPM_limit+1000.0, 0.35, 0.80, 0.0, 1.0, 2);
				the_car.setSfxExhaustMinVol(0.5);
			}
		}
	}

	public void addStockParts( Descriptor desc )
	{
		super.addStockParts( desc );

		getCar_LocalVersion();

		if (the_car.make == the_car.MAKE_BAIERN)
		{
			if (the_car.model == Baiern_models.MODEL_COUPESPORT_GT_III)
			{
				rpm_idle = 1250.0;
				time_spark_min	= sparkAngleTo4cycleTime(399.0);
				time_spark_inc	= sparkAngleTo4cycleTime(363.0)-time_spark_min;
				time_spark_RPM0	= 2250;
				time_spark_RPM1	= 7250;
				RPM_limit	= 8500;

				addPart( parts.engines.Baiern_Emer:0x00000044r, "Baiern_88er_crankshaft", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Er, "Baiern_crankshaft_bearing_bridge", desc );
				addPart( parts.engines.Baiern_Emer:0x00000042r, "Baiern_Devils_6SFi_cylinder_head", desc );
				addPart( parts.engines.Baiern_Emer:0x0000000Br, "Baiern_Devils_RaceMan6_transmission", desc );
				addPart( parts.engines.Baiern_Emer:0x00000049r, "Baiern_oil_pan", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Dr, "Baiern_alternator", desc );
			}
			else
			if (the_car.model == Baiern_models.MODEL_DEVILSPORT)
			{
				addPart( parts.engines.Baiern_Emer:0x00000044r, "Baiern_88er_crankshaft", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Er, "Baiern_crankshaft_bearing_bridge", desc );
				addPart( parts.engines.Baiern_Emer:0x00000042r, "Baiern_Devils_6SFi_cylinder_head", desc );
				addPart( parts.engines.Baiern_Emer:0x000000BCr, "Baiern_Devils_Tourist6_transmission", desc );
				addPart( parts.engines.Baiern_Emer:0x00000049r, "Baiern_oil_pan", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Dr, "Baiern_alternator", desc );
			}
			else
			if (the_car.model == Baiern_models.MODEL_DEVILSPORT_TURBO)
			{
				addPart( parts.engines.Baiern_Emer:0x00000044r, "Baiern_88er_crankshaft", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Er, "Baiern_crankshaft_bearing_bridge", desc );
				addPart( parts.engines.Baiern_Emer:0x00000042r, "Baiern_Devils_6SFi_cylinder_head", desc );
				addPart( parts.engines.Baiern_Emer:0x000000BCr, "Baiern_Devils_Tourist6_transmission", desc );
				addPart( parts.engines.Baiern_Emer:0x00000049r, "Baiern_oil_pan", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Dr, "Baiern_alternator", desc );
			}
			else
			if (the_car.model == Baiern_models.MODEL_DEVILSPORT_BITURBO)
			{
				addPart( parts.engines.Baiern_Emer:0x00000044r, "Baiern_88er_crankshaft", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Er, "Baiern_crankshaft_bearing_bridge", desc );
				addPart( parts.engines.Baiern_Emer:0x00000042r, "Baiern_Devils_6SFi_cylinder_head", desc );
				addPart( parts.engines.Baiern_Emer:0x000000BCr, "Baiern_Devils_Tourist6_transmission", desc );
				addPart( parts.engines.Baiern_Emer:0x00000049r, "Baiern_oil_pan", desc );
				addPart( parts.engines.Baiern_Emer:0x0000004Dr, "Baiern_alternator", desc );
			}
		}
	}

	public String isDynoable()
	{
		Part p;

		p = partOnSlot( 32 );
		if (!p)
			return "the engine is missing the alternator.";

		return super.isDynoable();
	}
}
