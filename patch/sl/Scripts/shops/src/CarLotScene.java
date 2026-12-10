package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.sound.*;

// OpenSLRR (#765): the car lot's scene: the multi-storey park (its ground,
// light and environment map), where each parking place is and the camera in
// front of it. CarLot extends it with the lot's logic.
public class CarLotScene extends GameType
{

	// resource ID constants
	final static int  RID_MAP_CARLOT = misc.carlot:0x00000001r;
	final static float	FLOOR_HEIGHT =3.3;
	final static int PARKS = 10;
	final static int FLOORS =10;
	// lot
	GameRef			map;
	CarLotData		data = new CarLotData();
	RenderRef		sun, suntype;
	GameRef			cam;
	public Vector3 getCarPos( int n )
	{
		Vector3 pos = new Vector3( data.kocsidummyPos[n%PARKS] );
		pos.y+=0.0+FLOOR_HEIGHT*(n/PARKS);
		return pos;
	}

	public Vector3 getCameraPos( int n )
	{
		////Vector3 pos = new Vector3( data.CameraPos[n%PARKS] );
		Vector3 pos = new Vector3( n%PARKS*2.75-12.25, 1.3, 8.0 );
		pos.y+=FLOOR_HEIGHT*(n/PARKS);
		return pos;
	}

	public Vector3 getCameraOri( int n )
	{
		////return data.CameraOri[n%PARKS];
		return new Vector3( 0.0, -0.2, 0.0 );
	}

	public CarLotScene()
	{
		createNativeInstance();
		map = new GroundRef( RID_MAP_CARLOT );
	}

	// The lot's environment map and its light.
	public void createLighting()
	{
		GfxEngine.setGlobalEnvmap( new ResourceRef( MW_Mod:0x0069r ));

		//lighting
		suntype = new RenderRef();
		suntype.duplicate( new RenderRef(misc.carlot:0x0025r) );
		sun = new RenderRef( map, suntype, "carlot light" );
	}

	public void destroyLighting()
	{
		//lighting
		sun.destroy();
		suntype.destroy();
	}

	// The camera in front of parking place n, rendering into the viewport.
	public void createCamera( int n, int viewport )
	{
		cam= new GameRef( map, GameRef.RID_CAMERA, getCameraPos(n).toString() +","+ getCameraOri(n).toString()+", 0x01,1.5,0.0", "s_cam" );
		cam.command( "zoom 60 5");
		cam.queueEvent( null, GameType.EVENT_COMMAND, "render " + viewport + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
	}
}
