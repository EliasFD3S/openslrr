package java.game.parts.rgearpart;

import java.render.osd.*;
import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.cars.*;
import java.game.parts.*;
import java.game.parts.bodypart.*;
import java.game.parts.enginepart.*;

public class Spring extends RGearPart
{
	float	force	= 20000.0;	// N/m
	float	damping	= 2000.0;	// N/(m/s)
	float	restlength = 0.39;	// m
	float	maxlength = 0.3;	// m
	float	minlength = 0.1;	// m
	float	designedMassOnWheel = 300.0;

	// OpenSLRR (#778): the body frequency this spring gives its corner, in Hz
	// (0.5 to 6). 0 (every stock spring) keeps the host's installation ratio
	// of 0.71. Set it in a spring's constructor or calcStuffs: about 1.3-1.6
	// for a road car, 1.8-2.2 sporty, 2.5-3 for a race car, 3.5 and up with
	// heavy downforce. The host picks the corner's motion ratio from its
	// parked load to reach it.
	float	rideFrequency = 0.0;

	// OpenSLRR (#780): this spring's corner bump stop, a progressive rubber
	// over the last bumpStopLength metres of compression (0 to 0.1),
	// bumpStopRate N/mm at the wheel as it touches (0 to 1000), three times
	// that fully squashed. Both 0 (every stock spring): the host's stop,
	// 25 mm at 1.5 times the wheel rate. Typical: 0.02-0.04 m, about 1-3
	// times the wheel rate (a 30 N/mm wheel: 30-90).
	float	bumpStopLength = 0.0;
	float	bumpStopRate = 0.0;

	final static int	WHL_FRONT = 0;
	final static int	WHL_REAR = 1;

	public Spring( int id )
	{
		super( id );

		name = "Spring";

		prestige_calc_weight = 20.0;
	}

	public void calcStuffs()
	{
		value = tHUF2USD(brand_prestige_factor * (force/4000.0 + 0.100/(maxlength - minlength)*10.0));
		brand_new_prestige_value = value / 3.0;
		damping = force * 0.15;

		name = name_prefix + " " + Float.toString(force,"%1.0f N/m")+" "+Float.toString(restlength*100.0/2.54, "%1.1f\"")+" spring";
		description = "It's a "+name+". It can be span up to "+Float.toString(maxlength*100.0/2.54, "%1.1f\"")+" and be compressed to "+Float.toString(minlength*100.0/2.54, "%1.1f\"")+".";
		restlength = PositionedNPm2RestLength(designedMassOnWheel, force, restlength);
	}

	public float getMessOnWheel(float totalMass, float frontLoad, int whichEnd)
	{
		if (whichEnd == WHL_FRONT)
			return totalMass*frontLoad/200.0;
		return totalMass*(100.0-frontLoad)/200.0;
	}

	public float GetSpringRate(float rl, float rl2, float load)
	{
		return load/(rl-rl2);
	}

	public float kg2N(float k)
	{
		return k*9.81;
	}

	public float kgfPmm2NPm(float kgfPmm)
	{
		return kgfPmm*1000.0*9.81;
	}

	public float PositionedNPm2RestLength(float massPerWheel, float NPm, float rl)
	{
/*		System.log(name+"->PositionedNPm2RestLength:");
		System.log("  massPerWheel = "+massPerWheel);
		System.log("  NPm          = "+NPm);
		System.log("  rl           = "+rl);*/

		float f1 = massPerWheel*9.81; // equals the force needed for 1m stroke

		rl = rl+f1/NPm;

//		System.log(" result: rl    = "+rl);

		return rl;
	}

	public void updatevariables()
	{
		WheelRef whl = getWheel();

		if (whl)
		{
			whl.setDamping( damping, damping );
			whl.setForce(force);
			if (rideFrequency > 0.0)
				whl.setRideFrequency(rideFrequency);
			if (bumpStopLength > 0.0 && bumpStopRate > 0.0)
				whl.setBumpStop(bumpStopLength, bumpStopRate);
			whl.setRestLen(restlength);
			whl.setMinLen(minlength);
			if (restlength>maxlength)
				whl.setMaxLen(restlength);
			else
				whl.setMaxLen(maxlength);

/*			System.log("  damping (spring)        = " + damping);
			System.log("  force                   = " + force );
			System.log("  restlength              = " + restlength );
			System.log("  minlength               = " + minlength );
			System.log("  maxlength (uncorrected) = " + maxlength );*/
		}
	}
}
