package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;

// OpenSLRR (#765): the one way a map is listed and loaded.
//
// A map is an RPK in maps\Addon_Maps\ whose script entry, a child of
// GameLogic.MAPS_ROOT, names the map's scene class: a class that extends
// Track (directly or through a <Map>Scene class), with a public constructor
// without arguments and the statics MapName, MapDescription, MapAuthor and
// MapImage. Valo City, the Test Track, the MWM tracks and add-on maps are all
// listed and loaded here; nothing constructs a map scene any other way.
public class MapRegistry
{
	final static Vector	maps;	// MapInfo, in MAPS_ROOT order

	// Lists every map. GameLogic calls it once at startup.
	public static Vector scan()
	{
		System.rpkScan( "maps\\Addon_Maps\\" );

		ResourceRef[] root = GameLogic.MAPS_ROOT.getChildNodes();
		maps = new Vector();

		for( int i=0; i<root.length; i++ )
		{
			GameRef xa = new GameRef();
			MapInfo info = xa.create( null, new GameRef(root[i]), "0,0,0,0,0,0", "map info" );
			if( info )
			{
				info.sceneType = root[i];
				maps.addElement( info );
			}
		}

		return maps;
	}

	// The map whose scene class (without java.game.) or map name is `name`.
	public static MapInfo find( String name )
	{
		if( maps && name )
		{
			String sceneClass = "java.game." + name;
			for( int i=0; i<maps.size(); i++ )
			{
				MapInfo info = maps.elementAt( i );
				if( info.sceneClass == sceneClass || info.MapName == name )
					return info;
			}
		}
		return null;
	}

	// Builds the map's scene and starts it: StartMap() enters it, or first
	// shows the map's own options.
	public static void load( MapInfo info )
	{
		if( info )
		{
			Track scene = info.createScene();
			if( scene )
			{
				scene.StartMap();
				if( scene.startDefault )
					GameLogic.changeActiveSection( scene );
			}
		}
	}

	// Builds the map's scene and enters it without its options (--bench-map).
	public static void enter( MapInfo info )
	{
		if( info )
		{
			GameState scene = info.createScene();
			if( scene )
				GameLogic.changeActiveSection( scene );
		}
	}

	public static void load( String name )
	{
		load( find( name ) );
	}
}
