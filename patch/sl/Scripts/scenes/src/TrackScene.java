package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.sound.*;

// OpenSLRR (#765): the scene of a driving map. It owns what the map puts in
// the world and how it is seen: the ground (Scene.map), the navigator, the
// spawn points, the triggers, the cameras and the rear-view mirror, and the
// resources a drive needs. Track extends it with the driving logic; a map
// (City, TestTrack, an add-on) extends Track. See docs/world/maps.md.
abstract public class TrackScene extends Scene
{

	//ezeket a leszarmazott allitsa be!
	abstract Vector3	posStart, posStart2;
	abstract Ypr		oriStart, oriStart2;
	//hold the id of the currently active trigger (shop, garage, etc)
	int				activeTrigger;
	Vector			trigger = new Vector();
	Osd				osd, MirrorOsd;
	Navigator		nav;
	Marker			mPlayer, mPlayer2;
	Player			player, player2;
	//cam
	GameRef			cam_external;	//external camera instance
	GameRef			cam, MirCam;	//currently active camera instance
	//GameRef		renderer;   // Current using camera
	GameRef			cameraTarget;	//car of the player (usually) or another bot
	GameRef			cameraTarget2;	//another car or object (police, racer, etc.)
	int				cameraMode;
	int				cameraNum;		//ha pl. tobb camera van az adott cameraMode-hoz (pl. belso, de lehet TV, ext, stb. is)
	Vector3			lastCamPos;
	Vector3			lastCrossPos;	//for TV-camera
	Viewport		vport2, vp2;
	final static int CAMMODE_NONE = 0;
	final static int CAMMODE_FOLLOW = 1;
	final static int CAMMODE_TV = 2;
	final static int CAMMODE_CHASE = 3;
	final static int CAMMODE_INVCH = 4;
	final static int CAMMODE_INTERNAL = 5;
	final static int CAMMODE_FREE = 6;
	final static int CAMMODE_POINT = 7;
	Rectangle	MirrorFrame, MapViewFrame;
	GameRef		MirCam2;
	public void Mirror( int mode )
	{
		if ( mode == 1)
		{
			if (!MirrorFrame)
				MirrorFrame = MirrorOsd.createRectangle( 0.0, -0.76, 1.04, 0.46, 2, new ResourceRef(MW_Mod:0x0023r) );
			
			if( !vp2 )
				vp2 = new Viewport( 16, 0.25, 0.02, 0.5, 0.2 );
			GameRef MirTrg = new GameRef(cameraTarget.getInfo(GII_OWNER));
			cameraTarget.command( "render " + vp2.id() +" "+ MirTrg.id() +" "+ 6);
			//renderer = cameraTarget;

			//MirCam = new Camera( map, vp2, 10, 100, 0.1, 50.0, 0.2, 5.0, 0, 0 );

		//MirCam2 = new GameRef( player.car.chassis, GameRef.RID_CAMERA, player.car.getPos().toString() +","+ player.car.getOri().toString()+", 0x01,1.5,0.0", "s_cam" );
		//cam.command( "zoom 60 5");
		//cam.queueEvent( null, GameType.EVENT_COMMAND, "render " + vp2.id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
		//cam.queueEvent( null, GameType.EVENT_COMMAND, "look "+ cars[curcar].id() +" 0.0, 0.0, 0.0");
		//cam.queueEvent( null, GameType.EVENT_COMMAND, "look "+ map.id() +" 0.0, 0.0, -1000.0");

		//MirCam2.command( "install 0 " + player.car.id()+" 0 0 0 "+"0 0 0");//pos.x+" "+pos.y+" "+pos.z );

			vp2.activate( Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET );
		}
		else
		if ( mode == 0)
		{
			if (MirrorFrame)
			{
				MirrorFrame.finalize();
				MirrorFrame=null;
			}
			if (vp2)
			{
				vp2.deactivate(); 
				vp2=null;
			}
		}
	}

	//call this after camera settings have been changed
	public void resetCamera()
	{
		if( cameraMode == CAMMODE_TV || cameraMode == CAMMODE_FOLLOW )
		{
			cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
			renderer = cam;

			if(MB_Animator) MB_Animator.changeCam(renderer);
		}
//		else
//			System.log( "cannot reset unsupported cam type" );
	}

	public void changeCamTV( )//Vector3 destPos )
	{
		if ( !cameraTarget ) return;
		if ( !cameraTarget.id() ) return;
		Vector3	destPos = cameraTarget.getPos();
		if ( !destPos ) return;
		Vector3 actdestPos = new Vector3(destPos);
        Vector3 vel = cameraTarget.getVel();
		if (vel)
		{
			vel.mul(3.0f);
			destPos.add(vel);
		}

		if( cameraMode == CAMMODE_INTERNAL && !cameraNum )
			player.car.command( "filter 3 0" );	//running geart kifilterezzuk

		Vector3 camPos;

		if (cameraMode == CAMMODE_FREE)
		{
			player.controller.command( "leave " + cam.id() );
			player.controller.command( "controllable " + player.car.id() );
			player.controller.activateState( 5, 0 );

			lastCrossPos = map.getNearestCross( destPos, 0 );	//ToDo: getnearestCamera
			if (cam)
				camPos = cam.getPos();
			else
				camPos = destPos;
		} else
		{
			camPos = map.getNearestCross( destPos, 0 );	//ToDo: getnearestCamera
			if (camPos)
			{
				if (cameraMode == CAMMODE_TV)
				if (lastCrossPos)
				if (camPos.distance( lastCrossPos ) < 0.1)
				{
					//ha esetleg valtozott a cameratarget...
					ResourceRef bone = new ResourceRef(	cameraTarget.getInfo(GameType.GII_BONE) );
					cam.command( "look " + bone.id() + " 0,0,-1" );

					return;
				}
				lastCrossPos = new Vector3(camPos);
				camPos.y += 0.2 + 3.0*Math.random();
			} else
			{
				if (cam)
					camPos = cam.getPos();
				else
					camPos = destPos;
				if (!camPos)
					camPos = lastCamPos;
			}

			if (cameraMode == CAMMODE_TV)
			{
				if (lastCamPos)
				{
					if (camPos.distance( lastCamPos ) < 0.1)
						return;
					if (lastCamPos.distance(actdestPos) < camPos.distance(actdestPos))
						return;	//jobb a mostani
				}
			} else
				addTimer( 3,3 );	//start changing cameras every 3 seconds
		}

		changeCamNone();
		if (!camPos)	return;

		Vector3 pTemp = new Vector3(actdestPos);
		pTemp.sub( camPos );
		Ypr yTemp = new Ypr( pTemp );

//		cam = new GameRef( map, GameRef.RID_CAMERA, camPos.toString() + "," + yTemp.toString() + ",0x06", "track tv cam" );
		cam = new GameRef( map, GameRef.RID_CAMERA, camPos.toString() + "," + yTemp.toString() + ",0x02", "track tv cam" );
		cam.command( "autozoom 1 0 " + (0.2+Math.random()*0.8) + " " + (Math.random()*0.2) );
		cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
		renderer = cam;
		if(MB_Animator) MB_Animator.changeCam(renderer);
		cam.command( "torque 0.1" );
		cam.command( "roll " + (Math.random()-0.5) );

		lastCamPos = new Vector3(camPos);
		cameraMode = CAMMODE_TV;

//		if (cameraTarget)
//		{
//			GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
//			con.command( "viewport 0");// + osd.getViewport().id() );
			ResourceRef bone = new ResourceRef(	cameraTarget.getInfo(GameType.GII_BONE) );
			cam.command( "look " + bone.id() + " 0,0,-1" );
//			if ( osdEnabled )
//				cameraTarget.command( "osd "+ osd.id() +" "+ con.id());	//enable osd
//		} else
//			cam.command( "look " + map.id() + destPos.toString() );
	}

	public void changeCamInternal( )//Vector3 pos )
	{
		if (!cameraTarget)	return;
		if (!cameraTarget.id())	return;

		if (cameraMode == CAMMODE_FREE)
		{
			player.controller.command( "leave " + cam.id() );
			player.controller.command( "controllable " + player.car.id() );
			player.controller.activateState( 5, 0 );
		}

//		changeCamNone();

		int cameras = cameraTarget.getInfo( GameType.GII_RENDER );
		if (cameras == 0)	return;

		if (cameraMode == CAMMODE_INTERNAL)
		{//change to _next_ int.cam.
			if (++cameraNum >= cameras)
				cameraNum = 0;

			if(cameras>2 && cameraNum >= cameras-2) // Skip mirror and look back cameras
				cameraNum = 0;

			GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
			cameraTarget.command( "render " + osd.getViewport().id() +" "+ con.id() +" "+ cameraNum);
			renderer = cameraTarget;
			if(MB_Animator) MB_Animator.changeCam(renderer);
		} else
		{
			GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
			if (cam)
			{
				lastCamPos = cam.getPos();
				cam.command( "hide " + osd.getViewport().id());
				if (cam != cam_external)
					cam.destroy();	//TV
			}

			if (cameraNum < 0)
				cameraNum = (-cameraNum)%cameras;
			else
				cameraNum = 0;

			cameraTarget.command( "render " + osd.getViewport().id() +" "+ con.id() +" "+ cameraNum);
			renderer = cameraTarget;
			if(MB_Animator) MB_Animator.changeCam(renderer);
//			if ( osdEnabled )
//				cameraTarget.command( "osd 0 " + con.id());	//disable osd
		}
		cameraMode = CAMMODE_INTERNAL;

		if( !cameraNum )
			player.car.command( "filter 3 2" );	//running geart kifilterezzuk
		else
			player.car.command( "filter 3 0" );	//running geart kifilterezzuk

	}

	public void changeCamInternal( int num )
	{
		if (cameraMode == CAMMODE_INTERNAL)
		{
			GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
			cameraTarget.command( "render " + osd.getViewport().id() +" "+ con.id() +" "+ num);
			renderer = cameraTarget;
			if(MB_Animator) MB_Animator.changeCam(renderer);
		}
		else
		{
			cameraNum = -num;
			changeCamInternal();
		}
	}

	void makeCamExternal()	//ennek ki kellene kapcsolnia a renderert, ha az nem az ext. cam.
	{
		Vector3	pos;

		if (cameraMode == CAMMODE_FREE)
		{
			player.controller.command( "leave " + cam.id() );
			player.controller.command( "controllable " + player.car.id() );
			player.controller.activateState( 5, 0 );
		}

		if( cameraMode == CAMMODE_INTERNAL && !cameraNum )
			player.car.command( "filter 3 0" );	//running geart kifilterezzuk


		if (cam_external)
			if (!cam_external.id())
				cam_external = null;	//drop

		if( cam_external )
		{
			if (renderer)
			if (renderer != cam_external)
			{
				renderer.command( "hide " + osd.getViewport().id());
				renderer = null;
			}
/*			if (cameraMode == CAMMODE_INTERNAL)
			{
//				GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
				cameraTarget.command( "hide " + osd.getViewport().id());// +" "+ con.id());
//				if ( osdEnabled )
//					cameraTarget.command( "osd "+ osd.id() +" "+ con.id());	//enable osd
			}
*/			if (cam && cam != cam_external)
			{
				cam.destroy();	//TV
				cam = null;
			}

			cam = cam_external;
		}

		if (!cam_external)
		{
			changeCamNone();
			
			if (lastCamPos)
				pos = lastCamPos;
			else
				pos = new Vector3(0,-10000,0);	//patch
				
			Vector3 pTemp = cameraTarget.getPos();
			if (!pTemp)
			{
//				System.log("Missing cameratarget! Ext.camera not created!");
				return;
			}
			Ypr yTemp;
			pTemp.sub( pos );

			//ha tul mesze ment (tvben), lerakjuk moge
			if( pTemp.length() > 70.0 )
			{
				pos = cameraTarget.getPos();
				if (!pos)	return;
				Vector3 displ = new Vector3( pTemp );
				displ.normalize();
				displ.mul( 5.0 );

				pTemp = new Vector3( pos );
				pos.sub( displ );
				pos.y+=2.0;

				pTemp.sub( pos );

				yTemp = new Ypr( pTemp );
			}
			else
			{
				yTemp = new Ypr( pTemp );
			}

			cam = new GameRef( map, GameRef.RID_CAMERA, pos.toString() + "," + yTemp.toString() + ",0x02, 1.0,0, 0.01", "external track cam" );
			cam_external = cam;

			lastCamPos = new Vector3(pos);
		} 
	}

	public void changeCamFollow( )//Vector3 pos )
	{
		makeCamExternal();

		cam.command( "dist 2.0 10.0");
		cam.command( "smooth 0.5 0.5");
		cam.command( "force 1.6 0.5 -0.7" );	//defaults are in config.java
		cam.command( "torque 0.1" );
		cam.command( "roll 0" );
		cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
		renderer = cam;
		if(MB_Animator) MB_Animator.changeCam(renderer);

		GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
		con.command( "camera " + cam.id() );

		cameraMode = CAMMODE_FOLLOW;
	}

	public void changeCamPoint( Vector3 pos )
	{
		makeCamExternal();

		ResourceRef bone = new ResourceRef(	cameraTarget.getInfo(GameType.GII_BONE) );

		Vector3 pTemp = cameraTarget.getPos();
		if (!pTemp)	return;
		pTemp.sub( pos );
		Ypr yTemp = new Ypr( pTemp );

		cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
		renderer = cam;
		if(MB_Animator) MB_Animator.changeCam(renderer);
		cam.command( "move " + bone.id() + " 0,1,0 0.1 0,-0.2,-3" );
		cam.command( "look " + map.id() + " "+pos.x+","+pos.y+","+pos.z );
		cam.command( "roll " + (Math.random()-0.5) );
		cameraMode = CAMMODE_POINT;
	}

	public void changeCamChase()
	{
		if (!cameraTarget2)
		{
			changeCamFollow();
		} else
		if (!cameraTarget2.id())
		{
			changeCamFollow();
		} else
		{
			makeCamExternal();

			ResourceRef bone = new ResourceRef(	cameraTarget.getInfo(GameType.GII_BONE) );
			cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
			renderer = cam;
			if(MB_Animator) MB_Animator.changeCam(renderer);
//			cam.command( "move " + bone.id() + " 0,1,0 0.1 0,-0.2,-8" );
			float roll = Math.random()-0.5;
			cam.command( "move " + bone.id() + " 0,"+(Math.random())+",0 0.01 " + roll*-3.0 + ",-0.2," + (-3-5*Math.random()) );
			cam.command( "look " + cameraTarget2.id() + " 0,0,-1 " + roll*0.6 + ",0,-1" );
			cam.command( "roll " + roll );
			cam.command( "zoom " + (20.0+70.0*Math.random()) +" 5" );
		}
		cameraMode = CAMMODE_CHASE;
	}

	public void changeCamInvChase()
	{
		if (!cameraTarget2)
		{
			changeCamFollow();
		} else
		if (!cameraTarget2.id())
		{
			changeCamFollow();
		} else
		{
			makeCamExternal();

			ResourceRef bone = new ResourceRef(	cameraTarget2.getInfo(GameType.GII_BONE) );
			cam.command( "render " + osd.getViewport().id() + " 0 0 1 " + (Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET) );
			renderer = cam;
			if(MB_Animator) MB_Animator.changeCam(renderer);
//			cam.command( "move " + bone.id() + " 0,1,0 0.1 0,-0.2,-8" );
//			cam.command( "look " + cameraTarget.id() + " 0,0,-1" );
			float roll = Math.random()-0.5;
			cam.command( "move " + bone.id() + " 0,"+(Math.random())+",0 0.01 " + roll*-3.0 + ",-0.2," + (-3-5*Math.random()) );
			cam.command( "look " + cameraTarget.id() + " 0,0,-1 " + roll*0.6 + ",0,-1" );
			cam.command( "roll " + roll );
			cam.command( "zoom " + (20.0+70.0*Math.random()) +" 5" );
		}
		cameraMode = CAMMODE_INVCH;
	}

	public void changeCamFree()
	{
//'freestyle' camera for debug
		makeCamExternal();
		player.controller.command( "leave " + player.car.id() );
		player.controller.command( "controllable " + cam.id() );
		player.controller.activateState( 5, 1 );
		cameraMode = CAMMODE_FREE;
	}

	public void enablePicInPic()
	{
//debug test:
//		vport2 = new Viewport( 12, 0.1, 0.1, 0.3, 0.3 );
		vport2 = new Viewport( 12, 0.99, 0.01, 0.3, 4.0/3.0, -1.0, 0.0 );
		vport2.activate( Viewport.RENDERFLAG_CLEARDEPTH | Viewport.RENDERFLAG_CLEARTARGET );
		GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
		cameraTarget.command( "render " + vport2.id() +" "+ con.id() +" "+ cameraNum);
//		renderer = cameraTarget;
	}

	public void changeCamNone()
	{
		if (renderer)
		{
			renderer.command( "hide " + osd.getViewport().id());
			renderer = null;
		}

		if( cameraMode == CAMMODE_INTERNAL && !cameraNum )
			player.car.command( "filter 3 0" );	//running geart kifilterezzuk

/*		if (cameraMode == CAMMODE_INTERNAL)
		{
//			GameRef con = new GameRef(cameraTarget.getInfo(GII_OWNER));
			cameraTarget.command( "hide " + osd.getViewport().id());// +" "+ con.id());
		}
*/		if( cam )
		{
			cam.destroy();
			if (cam_external == cam)
				cam_external = null;
			if (renderer == cam)
				renderer = null;
			cam = null;
		}
	}

	public void refreshCamera()
	{
		if (cameraMode == CAMMODE_FOLLOW)
		{
			changeCamNone();
			changeCamFollow();
		}
		else
		if (cameraMode == CAMMODE_INTERNAL)
			changeCamInternal();
		else
		if (cameraMode == CAMMODE_TV)
			changeCamTV();
		else
		if (cameraMode == CAMMODE_CHASE)
			changeCamChase();
		else
		if (cameraMode == CAMMODE_INVCH)
			changeCamInvChase();
	}

	public void changeCamTarget( GameRef obj )
	{
		if (cameraTarget == obj)
			return;
//		if (cameraMode == CAMMODE_INTERNAL)
		if (renderer && cameraTarget)
		if (renderer.id() == cameraTarget.id())
		{
			renderer.command( "hide " + osd.getViewport().id());
			renderer = null;
		}
		cameraTarget = obj;
		refreshCamera();
	}

	public Trigger addTrigger( Trigger t, Vector3 pos, RenderRef marker, String handler )
	{
		trigger.addElement(t);
		addNotification( t.trigger, EVENT_TRIGGER_ON, EVENT_SAME, null, handler );
		addNotification( t.trigger, EVENT_TRIGGER_OFF, EVENT_SAME, null, handler );
		
		if( marker )
		{
			t.marker = nav.addMarker( marker, pos, 0 );
			t.nav = nav;
		}

		return t;
	}

	public Trigger addTrigger( Vector3 pos, GameRef type, RenderRef marker, String handler, float r, String alias )
	{
		return addTrigger( new Trigger( map, null, pos, r, alias ), pos, marker, handler );
	}

	public void removeTrigger( Trigger t )
	{
		if( t )
		{
			remNotification( t.trigger, EVENT_TRIGGER_ON|EVENT_TRIGGER_OFF );
			trigger.removeElement(t);
			t.finalize();
		}
	}

	// The particles and sounds every drive uses, loaded before the drive starts.
	public void cacheSceneResources()
	{
		new ResourceRef( particles:0x0106r ).cache(); //def spark
		new ResourceRef( particles:0x0002r ).cache(); //def smoke
		new ResourceRef( particles:0x000Ar ).cache(); //def skidmark

		new SfxRef( sound:0x000Br ).cache(); //def collision
		new SfxRef( sound:0x0006r ).cache(); //def skid
		new SfxRef( sound:0x0015r ).cache(); //def horn
		new SfxRef( sound:0x000Ar ).cache(); //def ignition
		new SfxRef( sound:0x0017r ).cache(); //def gear up
		new SfxRef( sound:0x0018r ).cache(); //def gear down
		new SfxRef( sound:0x001Ar ).precache(); //def air
		new SfxRef( sound:0x000Dr ).precache(); //tyre out
	}

	// Removes the sky, the sun and the map's world (water, traffic,
	// pedestrians, ground) when the drive leaves the map.
	public void unloadScene()
	{
		//kill sky and sun
		remSceneElements();

		map.setWater(new Vector3(0.0,-1000000.0,-1500.0), new Vector3(0.0,1.0,0.0), 300.0, 50.0);
		map.delTraffic();
		map.setPedestrianDensity( 0.0 );
		map.unload();
	}

	// How the map starts once MapRegistry has built it. By default it only
	// says so, and MapRegistry enters the scene. A map that asks for options
	// first (a mode, a layout) overrides it: it shows its dialog and, when the
	// player confirms, enters a new scene built with those options. The name
	// is the MWM Track Selector's, so an old add-on's StartMap still runs.
	// The scene is never entered from its own method: the game waits for that
	// method to end before it adopts the section.
	int		startDefault;

	public void StartMap()
	{
		startDefault = 1;
	}
}
