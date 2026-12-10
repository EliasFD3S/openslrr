package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;

// OpenSLRR (#765): what the game knows about a map before loading it.
// MapRegistry builds one per map from its RPK's script entry; the host fills
// the Map* fields from the scene class's statics (alias "map info") without
// building the scene. The field names are the MWM Track Selector's, so code
// that reads GameLogic.MapBox entries keeps working.
public class MapInfo
{
	String			MapName;
	String			MapDescription;
	String			MapAuthor;
	ResourceRef		MapImage;
	float			TS_Version;

	String			sceneClass;	// the scene class the map's script entry names
	ResourceRef		sceneType;	// that script entry (a child of GameLogic.MAPS_ROOT)

	// Builds the map's scene (alias "load scene": the class's constructor
	// runs, as `new X()`). The world is created when the scene is entered.
	public GameState createScene()
	{
		GameRef xa = new GameRef();
		return xa.create( null, new GameRef(sceneType), "0,0,0,0,0,0", "load scene" );
	}

	// The MWM Track Selector's entry point, kept for code written against
	// MapBox; it takes the same path as everything else.
	public void StartMap()
	{
		MapRegistry.load( this );
	}
}
