package java.game.parts;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.cars.*;

public class SfxTable extends Native
{
//	public native void finalize( );	//ha _ref lesz
	public native int getItems( );
	public native void clear( );
	public native void addItem( ResourceRef sfx, float pitch, float pmin, float pmax, float vmin, float vmax );

	// OpenSLRR #532: addItem heard only within a throttle window (loadMin to
	// loadMax, 0..1; it fades over 0.1 outside it) and for a variant: 0 any
	// engine, 1 stock engines only, 2 prepped engines only (a turbo or
	// supercharger, or a high output per litre).
	public native void addItemLoad( ResourceRef sfx, float pitch, float pmin, float pmax, float vmin, float vmax, float loadMin, float loadMax, int variant );
	// OpenSLRR #532: reverb on this table's sounds, its wet share (0 off, 1
	// all wet) and room size (0 small to 1 large).
	public native void setReverb( float mix, float size );
	// OpenSLRR #532: an echo on this table's sounds: its delay (s, at most
	// 0.5), feedback (0 to 0.9) and wet share (0 off).
	public native void setEcho( float delay, float feedback, float mix );
}
