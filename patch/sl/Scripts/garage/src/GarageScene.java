package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.render.osd.dialog.*;	//Text
import java.sound.*;

import java.game.parts.*;

// OpenSLRR (#765): the garage's scene: the room of each club and the ROC's
// open-air garage (ground, furniture, environment map), its lights (time of
// day, neon, the #235 ceiling fittings), the camera, the jack's mesh and
// physics box, and where the car stands. The ROC garage is garageIndex
// GameLogic.CLUBS. Garage extends it with the garage's logic.
public class GarageScene extends Scene
{

	final static int  RID_GARAGE1 =			misc.garage:0x0000007ar;
	final static int  RID_GARAGE1_STUFF =	misc.garage:0x00000042r;
	final static int  RID_GARAGE2 =			misc.garage:0x00000006r;
	final static int  RID_GARAGE2_STUFF =	misc.garage:0x00000018r;
	final static int  RID_GARAGE3 =			misc.garage:0x000000c7r;
	final static int  RID_GARAGE3_STUFF =	misc.garage:0x0000003cr;
	//roc "garage"
	final static int  RID_GARAGE4 =			misc.garage:0x0000002Fr;
	final static int  RID_GARAGE4_STUFF =	misc.garage:0x00000051r;
	int		garageIndex;
	int[]	garageID, garageStuffID;
	ResourceRef	[]	garageEnvMaps;
	RenderRef	light, lighttype;
	// OpenSLRR #235: garage ceiling fittings as script lights (java.render.SpotLight).
	SpotLight[]	fixtures;
	final static Vector3 StartPos = new Vector3 (0, 0, 0);
	final static Ypr StartYpr = new Ypr ( 0, 0, 0);
	final static Vector3 defLookPos = new Vector3(0, 0.0, 0.0);
	Player			player;
	Osd				osd;
	GameRef         camera;
	Vector3			cameraPos = new Vector3( -3.0, 1.5,-2.0 );
	Ypr				cameraOri = new Ypr( -2.05, -0.25, 0);
	// garage
	//GameRef         map;
	RenderRef		stuff;
	RenderRef		JackArm;
	PhysicsRef		JackPhys = new PhysicsRef();
	public GarageScene()
	{
		createNativeInstance();

		//patch
		InventoryItem x = new InventoryItem();

		garageID=new int[GameLogic.CLUBS+1]; garageStuffID=new int[GameLogic.CLUBS+1];
		garageID[0]=RID_GARAGE1; garageStuffID[0]=RID_GARAGE1_STUFF;
		garageID[1]=RID_GARAGE2; garageStuffID[1]=RID_GARAGE2_STUFF;
		garageID[2]=RID_GARAGE3; garageStuffID[2]=RID_GARAGE3_STUFF;
		garageID[3]=RID_GARAGE4; garageStuffID[3]=RID_GARAGE4_STUFF;

		garageEnvMaps = new ResourceRef[GameLogic.CLUBS+1];
		garageEnvMaps[0] = new ResourceRef( maps.skydome:0x0036r );
		garageEnvMaps[1] = new ResourceRef( maps.skydome:0x0037r );
		garageEnvMaps[2] = new ResourceRef( maps.skydome:0x0038r );
		garageEnvMaps[3] = new ResourceRef( maps.skydome:0x0039r );

		internalScene = 1;	//nem generalunk napot mint extra fenyforrast
	}

	// OpenSLRR #235: one spot light per twin-tube ceiling fitting. Positions are
	// in the local space of each garage's stuff mesh, 8 cm below the lower tube
	// of each pair (the rule of the engine's g1 fallback, legacy_neon.hpp).
	// The ROC garage (index 3) is open-air and has no fittings.
	void createFixtures( int index )
	{
		// Per-garage brightness: intensity in engine units, range in metres.
		// First version 24 / 20 m (too dim), then 48 / 26 m (too bright), 36 / 26 m.
		float intensity = 30.0, range = 26.0;
		if( index == 0 )
		{
			// garazs_01_targyak.scx, group texturak: 9 fittings
			intensity = 30.0; range = 26.0;
			fixtures = new SpotLight[9];
			fixtures[0] = createFixture( -14.05739, 6.43138,   5.03007, intensity, range );
			fixtures[1] = createFixture(  -8.68388, 6.43138,   5.03007, intensity, range );
			fixtures[2] = createFixture(  -3.03047, 6.43138,   5.03007, intensity, range );
			fixtures[3] = createFixture(   2.63350, 6.43138,   5.03007, intensity, range );
			fixtures[4] = createFixture(   8.82223, 6.43138,   5.03007, intensity, range );
			fixtures[5] = createFixture(   5.77201, 6.43138,  -4.00419, intensity, range );
			fixtures[6] = createFixture(  -5.88736, 6.43138,  -4.00419, intensity, range );
			fixtures[7] = createFixture(  12.71575, 6.43138,   1.23414, intensity, range );
			fixtures[8] = createFixture(  12.71575, 6.43138,  -5.19158, intensity, range );
		}
		else
		if( index == 1 )
		{
			// garazs2_targyak.scx, group neon: 10 fittings
			intensity = 30.0; range = 26.0;
			fixtures = new SpotLight[10];
			fixtures[0] = createFixture(  -7.04596, 5.42426,  -3.26745, intensity, range );
			fixtures[1] = createFixture(  -7.04596, 5.42426,   4.32187, intensity, range );
			fixtures[2] = createFixture(   0.02651, 5.42426,   4.32187, intensity, range );
			fixtures[3] = createFixture(   0.02651, 5.42426,  -3.26745, intensity, range );
			fixtures[4] = createFixture(   7.12191, 5.42426,   4.32187, intensity, range );
			fixtures[5] = createFixture(   7.12191, 5.42426,  -3.26745, intensity, range );
			fixtures[6] = createFixture(  14.09471, 5.42426,  -3.26745, intensity, range );
			fixtures[7] = createFixture(  14.09471, 5.42426,   4.32187, intensity, range );
			fixtures[8] = createFixture( -13.63311, 5.42426,  -3.26745, intensity, range );
			fixtures[9] = createFixture( -13.63311, 5.42426,   4.32187, intensity, range );
		}
		else
		if( index == 2 )
		{
			// garazs3targyak.scx, group Material #11345: 12 fittings
			intensity = 30.0; range = 26.0;
			fixtures = new SpotLight[12];
			fixtures[0] = createFixture( -12.53611, 5.69371,  -0.75343, intensity, range );
			fixtures[1] = createFixture(  20.72244, 5.52448,   6.01213, intensity, range );
			fixtures[2] = createFixture(  -6.72907, 6.41467,   9.38976, intensity, range );
			fixtures[3] = createFixture(  20.72244, 5.53801,  10.85484, intensity, range );
			fixtures[4] = createFixture( -12.53611, 5.69371,  -6.80128, intensity, range );
			fixtures[5] = createFixture(  -0.08248, 6.43135,  -3.24062, intensity, range );
			fixtures[6] = createFixture(  -0.08248, 6.43135,   1.71936, intensity, range );
			fixtures[7] = createFixture(   3.34185, 6.41467,   9.38976, intensity, range );
			fixtures[8] = createFixture(   9.71543, 6.43135,  -6.30282, intensity, range );
			fixtures[9] = createFixture(   9.71543, 6.43135,  -1.04061, intensity, range );
			fixtures[10] = createFixture(  13.13120, 6.41467,   9.38976, intensity, range );
			fixtures[11] = createFixture(  20.72244, 5.55018,   1.16555, intensity, range );
		}
	}

	SpotLight createFixture( float x, float y, float z, float intensity, float range )
	{
		SpotLight l = new SpotLight( stuff );
		l.setPosition( new Vector3( x, y, z ) );
		l.setDirection( new Vector3( 0.0, -1.0, 0.0 ) );
		l.setColor( 0xFFFFFF );
		l.setIntensity( intensity );
		l.setRange( range );
		l.setCone( 65.0, 80.0 );
		return l;
	}

	void destroyFixtures()
	{
		if( fixtures )
		{
			for( int i=0; i<fixtures.length; i++ )
				if( fixtures[i] )
					fixtures[i].destroy();
			fixtures = null;
		}
	}

	public void cameraSetup( GameRef cam )
	{
		cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) ); // render viewport_ID camera_ID flags //
		cam.command( "dist 1.0 10.0");
		cam.command( "smooth 0.05 0.5");
		cam.command( "zoom 60 5");
		cam.command( "force 0.3 0.5 -0.7" );	//defaults are in config.java
		cam.command( "torque 0.08" );

		if (player.car)
		{
			cam.command( "move " + player.car.id() + " 0,0,0 3.5" );
			cam.command( "look " + player.car.id() + " 0,0,0 0,0,0" );
		} else
		{
			cam.command( "move " + map.id() + " " + defLookPos.toString() + " 3.5" );
			cam.command( "look " + map.id() + " " + defLookPos.toString() + " 0,0,0" );
		}

		player.controller.reset();
		player.controller.activateState(ControlSet.CAMTURNSET);

	}

	// The room of garageIndex: its ground and its furniture.
	public void loadScene()
	{
		map = new GroundRef( garageID[garageIndex] );
		stuff = new RenderRef( map, garageStuffID[garageIndex], null );
	}

	// The jack's arm and the box the car stands on when it is down.
	public void createJack()
	{
		JackArm = new RenderRef( map, MW_Mod:0x0037r, null );
		JackPhys.createBox( map, 1.020, 0.01, 1.590, "Phys" );
	}

	public void destroyJack()
	{
		JackArm.destroy();
		JackPhys.destroy();
	}

	// Sky and sun by the hour, and the room's environment map.
	public void setupSceneLighting()
	{
		//---------------------------------time of day dependent stuff:
		// OpenSLRR #330: the ROC garage is open-air, so it gets the outdoor
		// sun of Scene.addSceneElements; the club garages stay interiors.
		// exit() and refresh() use the value set here.
		if( garageIndex == GameLogic.CLUBS )
			internalScene = 0;
		else
			internalScene = 1;
		addSceneElements( GameLogic.getTime() );
		GfxEngine.setGlobalEnvmap( garageEnvMaps[garageIndex] );
	}

	// The neon and the ceiling fittings.
	public void createLights()
	{
		// OpenSLRR #330: no ceiling neon in the open-air ROC garage; the sun
		// lights it (internalScene = 0 above).
		if( garageIndex != GameLogic.CLUBS )
		{
			lighttype = new RenderRef();
			lighttype.duplicate( new RenderRef(misc.garage:0x001Dr) );
			//lighttype.setLight( 0x00DC6464, 0x00646464, 0x00C8C8C8);
			light = new RenderRef( map, lighttype, "neon" );
		}
		// OpenSLRR #235: explicit lights for the ceiling fittings.
		createFixtures( garageIndex );
	}

	public void createCamera()
	{
		camera = new GameRef( map, GameRef.RID_CAMERA, cameraPos.x + ", 1.7, " + cameraPos.z + "," + cameraOri.toString() + ", 0x13, 1.0,1.0, 0.05", "Internal camera for garage" );
		cameraSetup( camera );
	}

	// Keeps the camera's place for the next visit.
	public void destroyCamera()
	{
		cameraPos = camera.getPos();
		cameraOri = camera.getOri();
		camera.destroy();
	}

	// Switches the lights off and removes the sky, the furniture and the room.
	public void unloadScene()
	{
		//leotjuk a villanyt
		destroyFixtures();	// OpenSLRR #235
		if( light )	// OpenSLRR #330: the ROC garage has none
		{
			light.destroy();
			lighttype.destroy();
			light = null;
			lighttype = null;
		}

		//----------------------------------------
		remSceneElements();
		//----------------------------------------

		stuff.destroy();
		map.unload();
	}
}
