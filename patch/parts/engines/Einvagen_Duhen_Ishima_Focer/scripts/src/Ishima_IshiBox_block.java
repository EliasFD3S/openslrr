package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.block.block_inline.*;
import java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.*;
import java.game.cars.*;


public class Ishima_IshiBox_block extends Block_Inline_OHC
{
	public Ishima_IshiBox_block( int id )
	{
		super( id );
		name = "Ishima IshiBox block";
		description = "";
		brand_new_prestige_value = 85.15;

		value = tHUF2USD(130);
		setMaxWear(kmToMaxWear(300000.0));

		bore = 93.0;

		crankshaft_slot_ID = 40;
		crankshaft_bearing_slot_ID = 97;
		transmission_slot_ID = 1;
		oil_pan_slot_ID = 37;
		cylinder_head_slot_ID = 47;

		cylinder_length_from_top = 123.66;
		crank_center_to_cylinder_top = 236.37;

		rpm_idle = 750.0;
		time_spark_min	= sparkAngleTo4cycleTime(326.0);
		time_spark_inc	= sparkAngleTo4cycleTime(348.0)-time_spark_min;
		time_spark_RPM0	= 3000;
		time_spark_RPM1	= 9000;
		RPM_limit	= 7500;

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
			// (scripts/gen_i4_sound_tables.py; loops' references 810, 2055, 3570, 4920, 7185 rpm).
			getStage();
			SfxTable tab;
			if (tab = the_car.getSfxTable(0))
			{
				tab.clear();
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000154r), 810.0, 0.0, 1458.0, 0.45, 0.50);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000155r), 2055.0, 1215.0, 2672.0, 0.26, 0.34);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000156r), 3570.0, 1952.0, 4641.0, 0.36, 0.48);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000157r), 4920.0, 3392.0, 6396.0, 0.42, 0.54);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000158r), 7185.0, 4674.0, RPM_limit+1500.0, 0.51, 0.61);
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
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000154r), 810.0, 0.0, 1539.0, 0.55, 0.40);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000155r), 2055.0, 1215.0, 2672.0, 0.12, 0.16);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000156r), 3570.0, 1952.0, 4641.0, 0.16, 0.22);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000157r), 4920.0, 3392.0, 6396.0, 0.19, 0.24);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000158r), 7185.0, 4674.0, RPM_limit+1500.0, 0.23, 0.27);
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

		if (the_car.make == the_car.MAKE_ISHIMA)
		{
			if (the_car.model == Ishima_models.MODEL_ENULA_WRY)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DEr, "Ishima_75er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E8r, "Ishima_crankshaft_bearing_bridge", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E1r, "Faktun_Group_Tran6_transmission", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E6r, "Ishima_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E7r, "Ishima_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E9r, "Ishima_WR_head_cylinder_head", desc );
			}
			else
			if (the_car.model == Ishima_models.MODEL_ENULA_WRZ)
			{
				rpm_idle = 750.0;
				time_spark_min	= sparkAngleTo4cycleTime(326.0);
				time_spark_inc	= sparkAngleTo4cycleTime(348.0)-time_spark_min;
				time_spark_RPM0	= 1000;
				time_spark_RPM1	= 9000;
				RPM_limit	= 7500;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000DEr, "Ishima_75er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E8r, "Ishima_crankshaft_bearing_bridge", desc );
				Transmission tranny = addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E1r, "Faktun_Group_Tran6_transmission", desc );
				tranny.end_ratio = 3.700;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E6r, "Ishima_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E7r, "Ishima_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E9r, "Ishima_WR_head_cylinder_head", desc );
			}
			else
			if (the_car.model == Ishima_models.MODEL_ENULA_WR_SUPERTURIZMO)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E0r, "Ishima_90er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E8r, "Ishima_crankshaft_bearing_bridge", desc );
				Transmission tranny = addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E1r, "Faktun_Group_Tran6_transmission", desc );
				tranny.end_ratio = 2.680;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E6r, "Ishima_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E7r, "Ishima_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000E9r, "Ishima_WR_head_cylinder_head", desc );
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
