package java.game;

// Weather control for scripts (#612), backed by the host WeatherController.
// Every setter blends from the current weather to the new value over
// `seconds` of real time (0 = at once). Rain, snow and thunder are stored but
// have no effect yet.
public class Weather
{
	public final static int	CLEAR		= 0;
	public final static int	FEW_CLOUDS	= 1;
	public final static int	SCATTERED	= 2;	// the default
	public final static int	BROKEN		= 3;
	public final static int	OVERCAST	= 4;
	public final static int	MIST		= 5;
	public final static int	FOG		= 6;

	public static native void setPreset( int preset, float seconds );

	// 0 clear .. 1 overcast.
	public static native void setCloudCover( float cover, float seconds );
	public static native float getCloudCover();

	// 0 .. 1, milky horizon.
	public static native void setHaze( float haze, float seconds );
	public static native float getHaze();

	// 0 .. 1, ground fog (1 is about 60 m of visibility).
	public static native void setFog( float fog, float seconds );
	public static native float getFog();

	// 0 .. 1, high thin clouds (cirrus).
	public static native void setCirrus( float cirrus, float seconds );
	public static native float getCirrus();

	// Cloud drift in m/s of game time; heading in degrees.
	public static native void setWind( float speed, float heading, float seconds );
	public static native float getWindSpeed();
	public static native float getWindHeading();

	// Reserved, 0 .. 1.
	public static native void setRain( float amount, float seconds );
	public static native float getRain();
	public static native void setSnow( float amount, float seconds );
	public static native float getSnow();
	public static native void setThunder( float amount, float seconds );
	public static native float getThunder();

	// 1 while a transition is running.
	public static native int isChanging();
}
