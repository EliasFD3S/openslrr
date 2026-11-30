package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.block.block_inline.*;
import java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.*;
import java.game.cars.*;


public class Shimutshibu_RC_B94S200_block extends Block_Inline_OHC
{
	public Shimutshibu_RC_B94S200_block( int id )
	{
		super( id );
		name = "Shimutshibu RC-B94S200 block";
		description = "";
		brand_new_prestige_value = 85.15;

		value = tHUF2USD(130);
		setMaxWear(kmToMaxWear(300000.0));

		bore = 94.0;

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
		time_spark_RPM1	= 7500;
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
			// (scripts/gen_i4_sound_tables.py; loops' references 758, 3000, 3998, 5512, 7005 rpm).
			getStage();
			SfxTable tab;
			if (tab = the_car.getSfxTable(0))
			{
				tab.clear();
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000159r), 758.0, 0.0, 1364.0, 0.45, 0.50);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Ar), 3000.0, 1136.0, 3900.0, 0.29, 0.39);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Br), 3998.0, 2850.0, 5197.0, 0.55, 0.75);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Cr), 5512.0, 3798.0, 7166.0, 0.68, 0.88);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Dr), 7005.0, 5237.0, RPM_limit+1500.0, 0.57, 0.67);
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
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000159r), 758.0, 0.0, 1439.0, 0.55, 0.40);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Ar), 3000.0, 1136.0, 3900.0, 0.13, 0.18);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Br), 3998.0, 2850.0, 5197.0, 0.25, 0.34);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Cr), 5512.0, 3798.0, 7166.0, 0.31, 0.39);
				tab.addItem(new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Dr), 7005.0, 5237.0, RPM_limit+1500.0, 0.26, 0.30);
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

		if (the_car.make == the_car.MAKE_SHIMUTSHIBU)
		{
			if (the_car.model == Shimutshibu_models.MODEL_FOCER_RC_200)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F5r, "Shimutshibu_72er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FBr, "Shimutshibu_crankshaft_bearing_bridge", desc );
				Transmission tranny = addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FAr, "Shimutshibu_RC_T5600R1_transmission", desc );
				tranny.end_ratio = 3.955;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FCr, "Shimutshibu_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FDr, "Shimutshibu_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FEr, "Shimutshibu_RC_DDSA1C_cylinder_head", desc );
			}
			else
			if (the_car.model == Shimutshibu_models.MODEL_FOCER_RC_300)
			{
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F5r, "Shimutshibu_72er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FBr, "Shimutshibu_crankshaft_bearing_bridge", desc );
				Transmission tranny = addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FAr, "Shimutshibu_RC_T5600R1_transmission", desc );
				tranny.end_ratio = 3.355;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FCr, "Shimutshibu_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FDr, "Shimutshibu_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FFr, "Shimutshibu_RC_DDSB3C_cylinder_head", desc );
			}
			else
			if (the_car.model == Shimutshibu_models.MODEL_FOCER_WRC)
			{
				rpm_idle = 750.0;
				time_spark_min	= sparkAngleTo4cycleTime(336.0);
				time_spark_inc	= sparkAngleTo4cycleTime(365.0)-time_spark_min;
				time_spark_RPM0	= 3000;
				time_spark_RPM1	= 7250;
				RPM_limit	= 7500;
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000F5r, "Shimutshibu_72er_crankshaft", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FBr, "Shimutshibu_crankshaft_bearing_bridge", desc );
				// OpenSLRR #526: the WRC's own sequential rally box (it had the road Focers' RC-T5600R1 with a 2.955 end ratio).
				Transmission tranny = addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000149r, "Shimutshibu_RC_S6R_transmission", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FCr, "Shimutshibu_oil_pan", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x000000FDr, "Shimutshibu_alternator", desc );
				addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000100r, "Shimutshibu_RC_DDSB8C_cylinder_head", desc );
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
