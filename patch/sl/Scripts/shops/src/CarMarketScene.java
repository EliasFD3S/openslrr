package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.render.osd.dialog.*;	//Text
import java.sound.*;

// OpenSLRR (#765): the car dealers' scene: the new and the used showroom
// (ground, furniture, lights), the parking places and the camera. CarMarket
// extends it with the dealer's logic.
public class CarMarketScene extends Scene
{

	// resource ID constants
	final static int  RID_MAP_DEALER = misc.dealer:0x0001r;
	final static int  RID_MAP_DEALER2 = misc.dealer2:0x0001r;
	final static int  RID_STUFF_DEALER = misc.dealer:0x000Fr;
	final static int  RID_STUFF_DEALER2 = misc.dealer2:0x000Dr;
	final static float	FLOOR_HEIGHT =3.3;
	GameRef			cam;
	int				used;
	DealerData		positions;
	int				numpos;
	RenderRef		stuff1;
	public Vector3 getCarPos( int n )
	{
		return new Vector3( positions.carPos[n] );
	}

	public Ypr getCarOri( int n )
	{
		Ypr ypr = new Ypr( positions.carOri[n] );
		ypr.y += 0.2-Math.random()*0.4;
		return ypr;
	}

	// The new or the used dealer's showroom and its parking places.
	public void loadScene()
	{
		if( used )
		{
			map = new GroundRef( RID_MAP_DEALER2 );
			positions = new DealerSHData();
			stuff1 = new RenderRef( map, RID_STUFF_DEALER2, null );
		}
		else
		{
			map = new GroundRef( RID_MAP_DEALER );
			positions = new DealerNewData();
			stuff1 = new RenderRef( map, RID_STUFF_DEALER, null );
		}
		numpos = positions.carPos.length;
	}

	// Sky and sun by the hour; the new dealer's own environment map.
	public void setupSceneLighting()
	{
		//---------------------------------time of day dependent stuff:
		addSceneElements( GameLogic.getTime() );

		if( !used )
			//habar ez nem internal scene, de gyorsan ujra-at-allitjuk az envmapot!
			GfxEngine.setGlobalEnvmap( new ResourceRef(maps.skydome:0x003Ar) );
		//-----------------------------------------------------------------------
	}

	public void createCamera( int viewport )
	{
		if( used )
			cam = new GameRef( map, GameRef.RID_CAMERA, "-3,2,0, 0,0,0, 0x13, 1.8,0.0, 0.05", "Car Dealer camera" );
		else
			cam = new GameRef( map, GameRef.RID_CAMERA, "10,2,-3, 0,0,0, 0x13, 1.8,0.0, 0.05", "Car Dealer camera" );

		cam.command( "render " + viewport + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
		cam.command( "dist 2.5 4.6");
		cam.command( "smooth 0.05 0.5");
		cam.command( "force 0.3 0.5 -0.7" );
		cam.command( "torque 0.06" );
		cam.command( "zoom 60 5");
	}

	public void unloadScene()
	{
		remSceneElements();
		map.unload();
		stuff1.destroy();
	}
}
