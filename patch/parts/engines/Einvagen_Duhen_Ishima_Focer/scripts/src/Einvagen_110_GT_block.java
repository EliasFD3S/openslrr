package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.block.block_inline.*;
import java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.*;
import java.game.cars.*;


public class Einvagen_110_GT_block extends Block_Inline_OHC
{
	public Einvagen_110_GT_block( int id )
	{
		super( id );
		name = "Einvagen 110 GT/GTK block";
		description = "";
		brand_new_prestige_value = 55.70;
 
		value = tHUF2USD(60);
		setMaxWear(kmToMaxWear(210000.0));

		bore = 80.0;

		crankshaft_slot_ID = 40;
		crankshaft_bearing_slot_ID = 97;
		transmission_slot_ID = 1;
		oil_pan_slot_ID = 37;
		cylinder_head_slot_ID = 47;

		cylinder_length_from_top = 123.66;
		crank_center_to_cylinder_top = 236.37;

		rpm_idle = 850.0;
		time_spark_min	= sparkAngleTo4cycleTime(315.0);
		time_spark_inc	= sparkAngleTo4cycleTime(355.0)-time_spark_min;
		time_spark_RPM0	= 2250;
		time_spark_RPM1	= 5500;
		RPM_limit	= 6500;

		cylinders	= 4;

		check4warnings();
	}

	// OpenSLRR #532: the turbo stage of Mark's SfxTables (old install).
	public int stage;

	protected void getStage()
	{
		stage = 0;//plenum or supercharger intake, and stock exhaust
		Part cylHead = getCylinderHead();
		if(cylHead)
		{
			Part intake = cylHead.getIntakeManifold();
			Part exhaust = cylHead.getExhaustHeader();
			if(exhaust)
			{
				if(exhaust.partOnSlot(53) instanceof Duhen_Racing_BoostMaster_turbocharger)
				{
					stage = 4;
				}
				else
			    if(exhaust.partOnSlot(53) instanceof Einvagen_GTK_9psi_supercharger)
				{
					stage = 5;
				}
				else
			    if(exhaust.partOnSlot(53) instanceof Ishima_WR_SuperTurizmo_turbocharger)
				{
					stage = 6;
				}
				else
			    if(exhaust.partOnSlot(53) instanceof Ishima_WRZ_turbocharger)
				{
					stage = 7;
				}
				else
			    if(exhaust.partOnSlot(53) instanceof Shimutshibu_RC_M3FCR15W7_turbocharger)
				{
					stage = 8;
				}
				else
			    if(exhaust.partOnSlot(53) instanceof Shimutshibu_RC_MWFCR22W12_turbocharger)
				{
					stage = 9;
				}
				else
			    {
					stage = 0; //N/A
				}
			}
		}
	}

	public void updatevariables()
	{
		super.updatevariables();

		getCar_LocalVersion();

		if (the_car)
		{
			// OpenSLRR #538: Mark's samples in tables built for a realistic engine
			// (scripts/gen_i4_sound_tables.py; loops' references 952, 3578, 4148, 6525, 7710 rpm).
			getStage();
			SfxTable tab;
			if (tab = the_car.getSfxTable(0))
			{
				tab.clear();
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Fr), 952.0, 0.0, 1714.0, 0.45, 0.50);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000150r), 3578.0, 1429.0, 4651.0, 0.40, 0.53);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000151r), 4148.0, 3399.0, 5392.0, 0.47, 0.64);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000152r), 6525.0, 3940.0, 8482.0, 0.44, 0.56);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000153r), 7710.0, 6199.0, RPM_limit+1500.0, 0.50, 0.59);
				if (stage == 4 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Fr), 5000.0, 2000.0, RPM_limit+1000.0, 0.05, 0.35);
				if (stage == 6 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000161r), 5000.0, 2000.0, RPM_limit+1000.0, 0.05, 0.35);
				if (stage == 7 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000163r), 5000.0, 2000.0, RPM_limit+1000.0, 0.05, 0.35);
				if (stage == 8 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000165r), 5000.0, 2000.0, RPM_limit+1000.0, 0.05, 0.35);
				if (stage == 9 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000167r), 5000.0, 2000.0, RPM_limit+1000.0, 0.05, 0.35);
				if (stage == 5)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000160r), 5000.0, 800.0, RPM_limit+1000.0, 0.15, 0.40);
			}

			if (tab = the_car.getSfxTable(1))
			{
				tab.clear();
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Fr), 952.0, 0.0, 1810.0, 0.55, 0.40);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000150r), 3578.0, 1429.0, 4651.0, 0.18, 0.24);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000151r), 4148.0, 3399.0, 5392.0, 0.21, 0.29);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000152r), 6525.0, 3940.0, 8482.0, 0.20, 0.25);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000153r), 7710.0, 6199.0, RPM_limit+1500.0, 0.23, 0.27);
				if (stage == 4 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Er), 5500.0, 3500.0, RPM_limit+1000.0, 0.80, 0.90);
				if (stage == 6 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000162r), 5500.0, 3500.0, RPM_limit+1000.0, 0.80, 0.90);
				if (stage == 7 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000164r), 5500.0, 3500.0, RPM_limit+1000.0, 0.80, 0.90);
				if (stage == 8 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000166r), 5500.0, 3500.0, RPM_limit+1000.0, 0.80, 0.90);
				if (stage == 9 && dynodata.P_turbo_waste > 0)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000168r), 5500.0, 3500.0, RPM_limit+1000.0, 0.80, 0.90);
				if (stage == 5)
					tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000160r), 5000.0, 800.0, RPM_limit+1000.0, 0.05, 0.12);
			}

			if (tab = the_car.getSfxTable(2))
			{
				tab.clear();
				the_car.setSfxExhaustMinVol(0.9);
			}
		}
	}

	public void addStockParts( Descriptor desc )
	{
		super.addStockParts( desc );

		getCar_LocalVersion();

		if (the_car.make == the_car.MAKE_EINVAGEN)
		{
			if (the_car.model == Einvagen_models.MODEL_110_GT)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D3r, "Einvagen_110_GT_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Ar, "Einvagen_crankshaft_bearing_bridge", desc );
				if (desc.power > 1.5)
				{
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000057r, "Einvagen_PerPro_GTA_transmission", desc );
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000062r, "Einvagen_PerPro_GTA_transmission_RWD_extension", desc );
				}
				else
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D6r, "Einvagen_110_GT_transmission", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000049r, "Einvagen_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Ar, "Einvagen_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D8r, "Einvagen_110_GT_cylinder_head", desc );
			}
			else
			if (the_car.model == Einvagen_models.MODEL_110_GTK)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D3r, "Einvagen_110_GT_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000005Ar, "Einvagen_crankshaft_bearing_bridge", desc );
				if (desc.power > 1.3)
				{
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000057r, "Einvagen_PerPro_GTA_transmission", desc );
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000062r, "Einvagen_PerPro_GTA_transmission_RWD_extension", desc );
				}
				else
					addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D7r, "Einvagen_110_GTK_transmission", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000049r, "Einvagen_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000004Ar, "Einvagen_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000D8r, "Einvagen_110_GT_cylinder_head", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000047r, "Einvagen_GTK_9psi_supercharger", desc );
			}
		}
	}

	public String isDynoable()
	{
		Part p;

		p = partOnSlot( 14 );
		if (!p)
			return "the engine is missing the alternator.";

		return super.isDynoable();
	}
}
