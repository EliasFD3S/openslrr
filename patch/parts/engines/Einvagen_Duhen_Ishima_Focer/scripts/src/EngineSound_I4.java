package java.game.parts.engines.Einvagen_Duhen_Ishima_Focer;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.cars.*;
import java.game.parts.bodypart.*;

// OpenSLRR #532: the stock I4 blocks' engine sounds, from Elias's EngineSounds
// samples (parts/engines/Einvagen_Duhen_Ishima_Focer/sounds/i4, the patched
// Einvagen_Duhen_Ishima_Focer.rpk 0x14A-0x163). Table 1 holds the idle loop,
// fading out by 2600 rpm; table 0 the rev loops from 1800 rpm, RevUp under
// load (throttle 0.25 and up) and RevDown off it (0.2 and below); table 2 the
// exhaust, louder with the throttle, with a little reverb. A brand's _Tuned
// loops play on a prepped engine (variant 2), its stock ones otherwise
// (variant 1). Each loop's pitch reference is the rpm it was recorded at.
public class EngineSound_I4
{
	final static int DUHEN = 0;
	final static int EINVAGEN = 1;
	final static int ISHIMA = 2;
	final static int SHIMUTSHIBU = 3;

	public static void set( Chassis car, int brand )
	{
		if (!car)
			return;
		SfxTable rev = car.getSfxTable(0);
		SfxTable idle = car.getSfxTable(1);
		SfxTable exhaust = car.getSfxTable(2);
		if (!rev || !idle || !exhaust)
			return;
		rev.clear();
		idle.clear();
		exhaust.clear();
		if (brand == DUHEN)
		{
			idle.addItem( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Ar), 820.0, 0.0, 2600.0, 0.60, 0.0 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Br), 1938.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 0 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Cr), 2859.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 0 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Dr), 3000.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 1 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Er), 4513.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 2 );
		}
		else if (brand == EINVAGEN)
		{
			idle.addItem( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000014Fr), 736.0, 0.0, 2600.0, 0.60, 0.0 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000150r), 2730.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000151r), 2724.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000153r), 2716.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 2 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000154r), 2029.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 2 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000152r), 3008.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 1 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000155r), 3492.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 2 );
		}
		else if (brand == ISHIMA)
		{
			idle.addItem( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000156r), 750.0, 0.0, 2600.0, 0.60, 0.0 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000157r), 3981.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000158r), 3981.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Ar), 3008.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 2 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Br), 3014.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 2 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000159r), 2029.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 1 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Cr), 2705.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 2 );
		}
		else if (brand == SHIMUTSHIBU)
		{
			idle.addItem( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Dr), 1148.0, 0.0, 2600.0, 0.60, 0.0 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Er), 3714.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x0000015Fr), 3714.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 1 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000161r), 4901.0, 1800.0, 20000.0, 0.30, 0.85, 0.25, 1.0, 2 );
			rev.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000162r), 3274.0, 1800.0, 20000.0, 0.25, 0.70, 0.0, 0.2, 2 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000160r), 3278.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 1 );
			exhaust.addItemLoad( new ResourceRef(parts.engines.Einvagen_Duhen_Ishima_Focer:0x00000163r), 4360.0, 900.0, 20000.0, 0.35, 0.80, 0.0, 1.0, 2 );
		}
		exhaust.setReverb( 0.12, 0.35 );
		car.setSfxExhaustMinVol( 0.6 );
	}
}
