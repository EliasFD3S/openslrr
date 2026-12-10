package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;
import java.render.osd.dialog.*;
import java.sound.*;

// OpenSLRR (#765): Valo City's scene: its map entry (the statics MapRegistry
// lists, formerly MW_Mod's ValoCity_Track stub), the garage spawn points of
// each club, the ground and the navigator. Valocity extends it with the
// city's entry logic; City and CityScene hold the rest.
public class ValocityScene extends City
{
	final static String MapName = "Valo City";
	final static String MapDescription = "\n \n Welcome to ValoCity! \n \n There you can race with opponents from your club or take a part in 1/4 mile drag races.";
	final static String MapAuthor = "Author: Invictus";
	final static ResourceRef MapImage = new ResourceRef(MW_Mod:0x0053r);
	final static float	TS_Version = 1.0;

    public ValocityScene()
    {
		posGarage[0] = new Vector3( -278.518, 9.8, 1033.002 );
        oriGarage[0] = new Ypr( 1.580, 0.000, 0.000 );

        posGarage[1] = new Vector3( 355.381, 1.600, 418.244 );
        oriGarage[1] = new Ypr( -1.763, 0.000, 0.000 );

        posGarage[2] = new Vector3( -531.138, 5.050, -149.357 );
        oriGarage[2] = new Ypr( 2.077, 0.000, 0.000 );
  
		map = new GroundRef( maps.city:0x00000001r );
		nav = new Navigator( -23.482, -24.45, 5.828, maps.city.smallmap:0x00000001r, maps.city.smallmap:0x00000002r, maps.city.smallmap:0x00000005r, 8, 8, 8 );

		//for nr testing only:
		//posGarage[0] = new Vector3( -144.518, 10.214, 404.002 );

    }
}
