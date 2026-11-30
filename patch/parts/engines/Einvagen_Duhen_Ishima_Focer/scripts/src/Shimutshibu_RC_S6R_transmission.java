package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.*;

// OpenSLRR (#526): the Focer WRC's rally gearbox. The car shared the road
// Focers' RC-T5600R1; this box gives it a sequential dog box with straight-cut
// gears, ignition cut and auto-blip, short rally ratios and plate LSDs front
// and rear with a locking centre. It uses the RC-T5600R1's mesh and slots.
public class Shimutshibu_RC_S6R_transmission extends Transmission
{
	public Shimutshibu_RC_S6R_transmission( int id )
	{
		super( id );
		name = "Shimutshibu RC-S6R 6 speed sequential rally transmission";
		description = "The sequential gearbox of the Focer WRC. Straight-cut dog gears on a shift barrel change in 40 milliseconds: upshifts are taken flat out under an ignition cut, which makes the exhaust bang, and downshifts are blipped automatically. Short rally ratios, plate limited slip differentials front and rear and a locking centre differential. \n 1st:2.92   2nd:2.13   3rd:1.72   4th:1.41   5th:1.19   6th:1.03 \n \n end ratio:4.06:1";
		brand_new_prestige_value = 92.0;

		value = tHUF2USD(1450);
		setMaxWear(kmToMaxWear(30000.0));

		gears		= 6;
		ratio[0]	= 0;
		ratio[1]	= 2.92;
		ratio[2]	= 2.13;
		ratio[3]	= 1.72;
		ratio[4]	= 1.41;
		ratio[5]	= 1.19;
		ratio[6]	= 1.03;
		ratio[7]	= -3.0;
		end_ratio	= 4.06;
		starter_torque	= 40.0;

		amount_of_oil_needed = 0.0; // internally lubricated //
		best_lubrication_sliction=0.99;
		worst_lubrication_sliction=0.96;

		maxRPM = 10000.0;
		inertia = kgToInertia(5.5);

		drive_type = DT_FWD;
		drive_front_min = 0.25;
		drive_front_max = 0.75;
		def_drive_front = 0.45;
		drive_front = def_drive_front;

		diff_lock_min = 0.50;
		diff_lock_max = 0.50;
		def_diff_lock = 0.50;
		diff_lock = def_diff_lock;
	}

	public void addStockParts( Descriptor desc )
	{
		super.addStockParts( desc );

		addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000101r, "Shimutshibu_RC_X8550SR5_transmission_RWD_extension", desc );
	}

	public void fillDynoData( DynoData dd, int parentSlot )
	{
		super.fillDynoData( dd, parentSlot );

		// OpenSLRR #526: a sequential box (3), 40 ms up and 60 ms down, with
		// ignition cut, auto-blip and straight-cut gears.
		dd.gearbox_type		= 3.0;
		dd.upshift_time		= 0.04;
		dd.downshift_time	= 0.06;
		dd.ignition_cut		= 1.0;
		dd.auto_blip		= 1.0;
		dd.straight_cut		= 1.0;

		// OpenSLRR #506: 1.5-way plate LSDs, the rear tighter, and a centre
		// that locks under power as a rally car's active centre does.
		if (the_car)
		{
			WheelRef whl = the_car.getWheel(0); // FL //
			if (whl)
			{
				whl.setDifferential( 1, 50.0, 0.35, 0.15 );
				whl.setCenterDifferential( 1, 80.0, 0.45, 0.20 );
			}
			whl = the_car.getWheel(2); // RL //
			if (whl)
				whl.setDifferential( 1, 80.0, 0.50, 0.30 );
		}
	}
}
