package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.sound.*;

// OpenSLRR (#765): the driving logic of a map: the player's car, the OSD,
// hotkeys and menus, messages, events and timers. The scene it runs in
// (ground, cameras, triggers, spawn points) is TrackScene.
abstract public class Track extends TrackScene implements GameState
{
	final static int RID_CHEVYVAN = cars.traffic.chevy_van:0x00000005r;



	GameState		parentState;

	int				osdCounter;

	IngameMenu		ingameMenu;
	int				im_active;

	int				camRotate;

	int				killCar;
	int				Color_Number;

	final static int CMD_CHANGECAM_TV = 0;
	final static int CMD_INGAMEMENU = 1;
	final static int CMD_MECHANIC = 2;
	final static int CMD_CAMMOVE = 3;
	final static int CMD_OPPCAM = 4;
	final static int CMD_PAINT = 5;
	final static int CMD_OSDONOFF = 6;
	final static int CMD_CHANGECAM_INT = 7;
	final static int CMD_CHANGECAM_EXT = 8;
	final static int CMD_CRUISECONTROL = 9;
	final static int CMD_CHANGECAM_CHASE = 10;
	final static int CMD_CHANGECAM_INVCH = 11;
	final static int CMD_CHANGECAM_FREE = 12;
	final static int CMD_SIMSPEEDINC = 13;
	final static int CMD_SIMSPEEDDEC = 14;
	final static int CMD_SIMPAUSE = 15;
	final static int CMD_CAMROTATE = 16;
	final static int CMD_QUICKREPAIR = 17;
	final static int CMD_CHANGECAMTARGET = 18;
	final static int CMD_EXIT = 19;

	final static int CMD_MIRROR = 20;
	final static int CMD_REPAIR = 21;
	final static int CMD_MAP = 22;
	final static int CMD_LOOKBACK = 23;

// Hydraulic suspension:
	final static int	CMD_SUSP_FL		= 41;
	final static int	CMD_SUSP_F		= 42;
	final static int	CMD_SUSP_FR		= 43;
	final static int	CMD_SUSP_LS		= 44;
	final static int	CMD_SUSP_ALL	= 45;
	final static int	CMD_SUSP_RS		= 46;
	final static int	CMD_SUSP_RL		= 47;
	final static int	CMD_SUSP_R		= 48;
	final static int	CMD_SUSP_RR		= 49;

	final static int	CMD_SUSP_MODE	= 50;


	GameRef			cursor;

	//message display
	Text			messages;
	Text			infoline;
	int				msgtimers;
	int				osdEnabled;


	


	Mechanic mechanic;
	Painter painter;
	int		mc_active, pt_active;

	float		Rot, Speed, TimeTextWait, camDist;
	int			IntCamNumber, MirrorStatus = 0, TimeTextStatus, GetCarStatus = 0, RepairStatus = 0, MapStatus, OsdStatus, MapZ1, MapZ2;
	Text		TimeText, TimeText2;
	final static float GPS_Min_Zoom = 2, GPS_Max_Zoom = 3;

	GameRef		Test;
	RenderRef	Test_Render;

	Vector3 rota;

	public Track()
	{
		createNativeInstance();

		player=GameLogic.player;
		player2=GameLogic.player2;
	}
	public void animate()
	{
		/*if(player.car)
		{
			rota = new Vector3(Math.random()*0.1-0.05, Math.random()*0.1-0.05, 0);
			player.car.chassis.setSlotPos( 18, rota, null );
			player.car.chassis.setSlotPos( 23, rota, null );
		}*/

		//setMessage( Math.sqrt(player.car.getSpeedSquare())*3.6 ); // Car Speed

		if( TimeTextStatus == 1 && TimeTextWait < System.currentTime() )
		{
			float tim = System.timeWarp(-1.0);
			if( tim == 1.0 || tim == 0.0)
			{
				TimeTextStatus = 0;
				TimeText.changeText( "" );
			}
		}

		if( nav && nav.cam )
		{
			if( player.car )
			{
				Speed = Math.sqrt(player.car.getSpeedSquare()) * 0.08;
				if (Speed > GPS_Max_Zoom)
					Speed = GPS_Max_Zoom;
			}

			Vector3 CamPos;
			Ypr CamYpr;
			Vector3 RendererPos;
			Ypr RendererOri;

			if( renderer )
			{
				RendererPos = renderer.getPos();
				RendererOri = renderer.getOri();

				nav.gmCamera.setMatrix( new Vector3(RendererPos.x, 0.1, RendererPos.z),  new Ypr(RendererOri.y, 0.0, 0.0) );
				nav.rmCamera.setMatrix( new Vector3(RendererPos.x/100, 0.1, RendererPos.z/100),  new Ypr(RendererOri.y, 0.0, 0.0) );
			}

			if( Config.gpsMode == 0 && player.car || Config.gpsMode == 1 && player.car )// Follow car
			{	
				CamPos = player.car.getPos();
				Rot = 0;

				if(Config.gpsMode == 1)
					Rot = player.car.getOri().y;	
			}
			else
			if( Config.gpsMode == 2 && renderer || Config.gpsMode == 3 && renderer )
			{
				CamPos = RendererPos;
				Rot = 0;

				if(Config.gpsMode == 3)
					Rot = RendererOri.y;
			}
			
			nav.updateNavigator( player.car );			
			nav.cam.setMatrix( new Vector3(CamPos.x/100, GPS_Min_Zoom + Speed, CamPos.z/100),  new Ypr(Rot, -1.57, 0.0) );
		}

	// Car position for modders
	/*	if(player.car)
		{
			Vector3	CarVector = player.car.getPos();
			TimeText.changeText( "Pos: X: " + CarVector.x + ", Y: " + CarVector.y + ", Z: " + CarVector.z );

			Ypr CarYpr = player.car.getOri();
			TimeText2.changeText( "Car Rotation: Y: " + CarYpr.y + ", P: " + CarYpr.p + ", R: " + CarYpr.r );
		}//*/
	}


//----------------------------------------------------------------------

	final static public float Check( float key )
	{
		return Math.sqrt(key)+3.75;
	}
	public void enter( GameState prev_state )
	{

		float key = Math.random()*100;
		if( MainMenu.Check(key) != Math.sqrt(key)+3.75 ) Mirans_Mod_protection_error______Please_Resintal_Mirans_Mod();

		if( prev_state instanceof RaceSetup )
		{
		}
		else
		{
//			cameraMode = CAMMODE_FOLLOW;	//reset

			enterAsyncMode_Script();
			t.setPriority( Thread.MAX_PRIORITY );

			//test:
			GameLogic.autoSaveQuiet();
	
			//a gyerekosztalyok implementaljak a kov ket sort, az o enter() metodusukban!
			//Frontend.loadingScreen.show();
			//GfxEngine.flush();

			parentState=prev_state;

			MirrorOsd = new Osd( 1.0, 0.0, 18 );
			osd = new Osd();
			osd.menuKeysCreated = 1;
			//osd.iLevel=Osd.IL_KEYS;
			osd.alienMp = mp;

			//only for ects/intel demo
			//osd.createRectangle( 0.70, -0.80, 0.5, 0.4, -1, new ResourceRef(frontend:0x00AAr) );


			//---------------------------------time of day dependent stuff:
			addSceneElements( GameLogic.getTime() );
			//-----------------------------------------------------------------------

			msgtimers=0;
			messages=osd.createText( null, Frontend.largeFont, Text.ALIGN_CENTER, 0.0, -0.4 );
			TimeText=osd.createText( null, Frontend.largeFont, Text.ALIGN_CENTER, 0.0, -0.5 ); TimeText.changeColor(0xFFFFD600); //Yellow
			TimeText2=osd.createText( null, Frontend.largeFont, Text.ALIGN_CENTER, 0.0, -0.4 ); TimeText2.changeColor(0xFFFFD600); //Yellow

			setEventMask( EVENT_CURSOR|EVENT_COMMAND|EVENT_HOTKEY|EVENT_TRIGGER_ON|EVENT_TRIGGER_OFF|EVENT_TIME );

			//player
			player.render = new RenderRef( map, player.driverID, "player" );
			player.controller.command( "renderinstance " + player.render.id() );

			if (player.car)
			{
				if( GameLogic.gameMode != GameLogic.GM_DEMO )
				{
					lockCar();
					player.car.command( "setsteer 0" );

					//igy ha valtoztak a config beallitasok, az is szamit neki!
					player.car.setDefaultTransmission();
					player.car.setDefaultSteeringHelp();
					player.controller.command( "controllable " + player.car.id() );
				}

				lastCamPos = new Vector3( 0, 3, 6);
				lastCamPos.add( player.car.getPos() );
				changeCamTarget(player.car);
				changeCamFollow();// cameraPos );

				map.command( "obs_add " + player.car.id() );
			}

			if( GameLogic.gameMode == GameLogic.GM_MULTIPLAYER )
			{
				player2.render = new RenderRef( map, player2.driverID, "player2" );
				player2.controller.command( "renderinstance " + player2.render.id() );
				
				if(player2.car)
				{
					if( !posStart2 )
					{
						posStart2 = new Vector3(posStart.x+10, posStart.y, posStart.z);
						oriStart2 = new Ypr ( oriStart.y, oriStart.p, oriStart.r );
					}

					player2.car.setParent( map );
					player2.car.setMatrix( posStart2, oriStart2 );
					player2.car.command( "reset" );
					player2.car.command( "reload" );	//Fuel and NOS

					player2.car.command( "setsteer 0" );

					player2.car.setDefaultTransmission();
					player2.car.setDefaultSteeringHelp();
					player2.controller.command( "controllable " + player2.car.id() );
				}
			}

			ingameMenu=new IngameMenu( this );

			infoline=osd.createText( null, Frontend.mediumFont, Text.ALIGN_RIGHT, 0.97, 0.57);

			osd.endGroup();

			painter =  new Painter( player, osd, null, infoline, 1 );
			mechanic = new Mechanic( player, osd, null, infoline, 1 );

				osd.createHotkey( Input.RCDIK_TAB, Input.KEY|Osd.HK_STATIC, CMD_OSDONOFF, this );
				osd.createHotkey( Input.RCDIK_1, Input.KEY|Osd.HK_STATIC, CMD_SIMSPEEDDEC, this );
				osd.createHotkey( Input.RCDIK_2, Input.KEY|Osd.HK_STATIC, CMD_SIMSPEEDINC, this );
				osd.createHotkey( Input.RCDIK_3, Input.KEY|Osd.HK_STATIC, CMD_SIMPAUSE, this );
				osd.createHotkey( Input.RCDIK_4, Input.KEY|Osd.HK_STATIC, CMD_CAMROTATE, this );

			osd.createHotkey( Input.RCDIK_F1, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_INT, this );
			osd.createHotkey( Input.RCDIK_F2, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_TV, this );
			osd.createHotkey( Input.RCDIK_F3, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_EXT, this );
			osd.createHotkey( Input.RCDIK_F4, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_CHASE, this );
			osd.createHotkey( Input.RCDIK_F5, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_INVCH, this );
			osd.createHotkey( Input.RCDIK_F9, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAM_FREE, this );
		//cheat keys:
			if( GameLogic.cheats )
			{
				osd.createHotkey( Input.RCDIK_F6, Input.KEY|Osd.HK_STATIC, CMD_REPAIR, this );
				osd.createHotkey( Input.RCDIK_F10, Input.KEY|Osd.HK_STATIC, CMD_QUICKREPAIR, this );
				osd.createHotkey( Input.RCDIK_F11, Input.KEY|Osd.HK_STATIC, CMD_CHANGECAMTARGET, this );
			}

			osd.createHotkey( Input.AXIS_MENU, Input.VIRTUAL|Osd.HK_STATIC, CMD_INGAMEMENU, this );
			osd.createHotkey( Input.AXIS_CURSOR_BUTTON2, Input.VIRTUAL|Osd.HK_STATIC, CMD_CAMMOVE, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );

			osd.createHotkey( Input.RCDIK_0, Input.KEY|Osd.HK_STATIC, CMD_MIRROR, this );
			
			osd.createHotkey( Input.AXIS_MAP, Input.VIRTUAL|Osd.HK_STATIC, CMD_MAP, this );
			osd.createHotkey( Input.AXIS_HELP, Input.VIRTUAL|Osd.HK_STATIC, CMD_CRUISECONTROL, this );
			osd.createHotkey( Input.AXIS_LOOK_REAR, Input.VIRTUAL|Osd.HK_STATIC, CMD_LOOKBACK, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );			

		// Pneumatic suspension
			osd.createHotkey( Input.AXIS_SPECIAL_1, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_FL, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_2, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_F, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_3, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_FR, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_4, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_LS, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_5, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_ALL, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_6, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_RS, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_7, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_RL, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_SPECIAL_8, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_R, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_FIRE_PRI, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_RR, Event.F_KEY_PRESS|Event.F_KEY_RELEASE );
			osd.createHotkey( Input.AXIS_FIRE_SEC, Input.VIRTUAL|Osd.HK_STATIC, CMD_SUSP_MODE, this );

			MirrorOsd.show();

			osd.show();	//kulonfele messageknek, hotkeyeknek kell
			osdEnabled = 1;
			enableOsd( osdEnabled );	//player osd, navigator

			if( nav )
			{
				mPlayer = nav.addMarker( player );

				if( GameLogic.gameMode == GameLogic.GM_MULTIPLAYER )
					mPlayer2 = nav.addMarker( GameLogic.player2 );
			}

			
			Sound.changeMusicSet( Sound.MUSIC_SET_DRIVING );

			// special request: reset mouse and set sensitivity
			Input.getAxis (1, -1 - (Config.mouseSensitivity * 100.0f));

			addTimer( 1, 2 );	//one sec tick starter

//start automatic camerachanges
			if (1)
			if( GameLogic.gameMode == GameLogic.GM_DEMO )
				addTimer (5, 4 );
		}

		cacheSceneResources();

		if( GameLogic.gameMode == GameLogic.GM_QUICKRACE && !(prev_state instanceof RaceSetup) )
		{
		}
		else
		{
			Frontend.loadingScreen.display();	//waits! -------------------------------------
		}

		player.controller.reset();
		player.controller.activateState( ControlSet.DRIVERSET );

		player2.controller.reset();
		player2.controller.activateState( ControlSet.DRIVERSET );

		enableAnimateHook();
		
		Mirror(MirrorStatus);

		//Test = new GameRef( map, MW_Mod:0x0076r, "0,5,0"+","+"0,0,0," + 1, "nightracer1" );
		//Test = new GameRef( map, parts.wings:0x0028r, "0,5,0"+","+"0,0,0," + 1, "Wing" );
		//Test = new GameRef( map, cars.racers.addon:0x00000015r, "0,1,0"+","+"0,0,0," + 1, "Wing" );




		//Test_Render = new RenderRef( map, maps.skydome:0x0013r, "egbolt-dawn_02" );
		//Test_Render = new RenderRef( map, MW_Mod:0x0079r, "egbolt-dawn_02" );
	}

	public void exit( GameState next_state )
	{
		disableAnimateHook();

		if( next_state instanceof RaceSetup )
		{
		}
		else
		{	
			removeAllTimers();
			trigger.removeAllElements();

			changeCamNone();

			if (player.car)
			{
				map.command( "obs_rem " + player.car.id() );

				posStart = player.car.getPos();
				oriStart = player.car.getOri();
				player.controller.command( "leave " + player.car.id() );
			}

			player.render.destroy();
			releaseCar();

			if( killCar || GetCarStatus == 1 && GameLogic.gameMode == GameLogic.GM_CARREER )
			{
				player.car.destroy();
				player.car=null;
				killCar = 0;
			}

			if (GameLogic.gameMode==GameLogic.GM_MULTIPLAYER && player2.car)
			{
				map.command( "obs_rem " + player2.car.id() );

				posStart2 = player2.car.getPos();
				oriStart2 = player2.car.getOri();
				player2.controller.command( "leave " + player2.car.id() );

				player2.render.destroy();

				player2.car.command( "start" );
				player2.car.command( "reset" );
				player2.car.setParent( player2 );
				player2.car.setMatrix( null, null );
			}

			mechanic.hide();
			painter.hide();

			unloadScene();
			
			osdEnabled = 0;
			enableOsd( osdEnabled );

			if( nav )
			{
				//nav.hide();
				nav.remMarker( mPlayer );	mPlayer=null;

				if(GameLogic.gameMode==GameLogic.GM_MULTIPLAYER)
					nav.remMarker( mPlayer2 );	
				mPlayer2=null;
			}

			if (MirrorFrame)
				MirrorFrame.finalize();
			Mirror(0);

			osd.hide();
			osd=null;

			clearEventMask( EVENT_ANY );

			leaveAsyncMode_Script();

			GfxEngine.flush();

		}

		//allitsa vissza az 'idoszamitast' ha pl verseny vegen a lassitott mod kozben lepteti ki!
		System.timeWarp(1.0);


		player.controller.reset();
		player.controller.activateState( ControlSet.MENUSET );
	}
















	public void changeCamTarget2( GameRef obj )
	{
		if (cameraTarget2 == obj)
			return;
		if (renderer && cameraTarget2)
		if (renderer.id() == cameraTarget2.id())
		{
			renderer.command( "hide " + osd.getViewport().id());
			renderer = null;
		}
		cameraTarget2 = obj;
		if ((cameraMode == CAMMODE_CHASE)
		 || (cameraMode == CAMMODE_INVCH))
			refreshCamera();
	}





	//el/visszaveszi a kocsit a playertol
	public void lockCar()
	{
		if (player.car)
		{
			player.car.setParent( map );
			player.car.setMatrix( posStart, oriStart );
			player.car.command( "reset" );
			player.car.command( "reload" );	//Fuel and NOS
		}
	}

	public void releaseCar()
	{
		if (player.car)
		{
			player.car.setParent( player );
			player.car.command( "reset" );
		}
	}


	public void setMessage( String str )
	{
		messages.changeText( str );
		addTimer( 2, 0 );
		++msgtimers;
	}

	public void handleEvent( GameRef obj_ref, int event, int param )
	{
		//intet kellene visszadnia, jelezve, hogy feldolgozta-e az uzenetet!
		if( event == EVENT_TIME )
		{
			if( param == 0 )
			{
				if( !--msgtimers )
					messages.changeText( "" );	
			}
			else
			if( param == 2 )
			{
				addTimer( 1, 2 );	//one sec tick

				if( GameLogic.timeout )
				{
					if( !--GameLogic.timeout )
						GameLogic.changeActiveSection( parentState );
				}
			}
			else
			if( param == 3 )
			{
				if( cameraMode == CAMMODE_TV )
				{
//					if (player.car)
						changeCamTV();
					addTimer( 3, 3 ); //3mp-kent keresunk neki uj post
				}
			}
			else
			if( param == 4 )
			{
				if ( GameLogic.gameMode == GameLogic.GM_DEMO )
				{//random camera changes
					int	changed = 0;
					if (Math.random() > 0.3f)
					{
						int cam = 2.0*Math.random();
						cameraMode = 2+cam%3;
						changed++;
					} else
					{
						int	cam = 3.0*Math.random();
						changeCamInternal(1+cam%3);
					}

					if (Math.random() > 0.7f)
						if (cameraTarget2)
						{
							GameRef			t2 = cameraTarget2;
							
							if (renderer && cameraTarget)
							if (renderer.id() == cameraTarget.id())
							{
								renderer.command( "hide " + osd.getViewport().id());
								renderer = null;
							}
							cameraTarget2 = cameraTarget;
							cameraTarget = t2;
							changed++;
						}
					if (changed)
					{
						refreshCamera();
						addTimer (5, 4 );
					} else
					{
						addTimer (2, 4 );
					}
				}
			}
		}
	}


	public void handleEvent( GameRef obj_ref, int event, String param )
	{
		int	tok = -1;

		if( event == EVENT_CURSOR )
		{
			int	ec = param.token( ++tok ).intValue();

			int	cursor_id = param.token( ++tok ).intValue();
			if (ec == GameType.EC_RCLICK)
			{
				GameRef dest = new GameRef(param.token( ++tok ).intValue());
				int cat = dest.getInfo(GameType.GII_CATEGORY);
				if( cat == GIR_CAT_PART || cat == GIR_CAT_VEHICLE )
//					cam.command( "look " + dest.id() + " 0,0,0" );
					cam.command( "look " + dest.id() + " " + param.token( ++tok ) + "," + param.token( ++tok ) + "," + param.token( ++tok ) );
			} 
		}
	}


	public void handleMessage( Message m )
	{
		if( m.type == Message.MT_EVENT )
		{
			int	cmd=m.cmd;


			if( cmd == CMD_LOOKBACK )
			{
				if(cameraMode == CAMMODE_FOLLOW)
				{
					if( ((Event)m).flags )	//press
					{
						//makeCamExternal();

						Vector3 v = new Vector3();
						v.diff( cameraTarget.getPos(), cam.getPos() );
						camDist = v.length();

						Vector3 Dist = new Vector3( 0.0, 1.5, -camDist );// distance
						Vector3 b = cameraTarget.getPos();
						float CarOri = cameraTarget.getOri().y;

						Dist.rotate( new Ypr( CarOri, 0.0, 0.0 ) ); // rotate Dist Vector
						Dist.sub( new Vector3( -b.x, -b.y, -b.z) );	// Set Pivot of rotate

						cam.command( "force 2.0 1.0 -1.0" );	//defaults are in config.java
						cam.command( "simulate 0" );

						ResourceRef bone = new ResourceRef(	cameraTarget.getInfo(GameType.GII_BONE) );
						cam.command( "move " + bone.id() + " 0,1.5,-" + camDist + " 0.001 0,-0.2, 0" );
						cam.command( "look " + bone.id() + " 0,1.3,0" );

						Dist.y += 1;
						cam.setMatrix( Dist, new Ypr(CarOri+3.14, 0, 0) );
					}
					else
					{
						changeCamFollow();

						Vector3 Dist = new Vector3( 0.0, 2.0, 0.9*camDist );// distance
						Vector3 b = cameraTarget.getPos();
						float CarOri = cameraTarget.getOri().y;

						Dist.rotate( new Ypr( CarOri, 0.0, 0.0 ) ); // rotate Dist Vector
						Dist.sub( new Vector3( -b.x, -b.y, -b.z) );	// Set Pivot of rotate

						cam.setMatrix( Dist, new Ypr(CarOri, 0, 0) );
					}
				}
				else
				if(cameraMode == CAMMODE_INTERNAL)
				{
					if( ((Event)m).flags )	//press
					{
						IntCamNumber = cameraNum; //Member current camera number

						changeCamInternal(5);
					}
					else //Relase
					{
						changeCamInternal(IntCamNumber); //Back to old camera
					}
				}
			}
			else
			if( cmd == CMD_MIRROR )
			{
				MirrorStatus += 1;
				if (MirrorStatus >= 2) MirrorStatus = 0;

				Mirror(MirrorStatus);
			}
			else
			if( cmd == CMD_MAP )
			{
				if( nav )
				{
					if( MapStatus == 1 ) // ON
					{
						osd.vp.resize( 0, 0, 1, 1 );
						nav.hide();
						enableOsd(OsdStatus);
						MapViewFrame.finalize();
						GPS_Min_Zoom = MapZ1;
						GPS_Max_Zoom = MapZ2;

						MapStatus = 0;
					}
					else // OFF
					{
						OsdStatus = osdEnabled;
						enableOsd(0);
						MapViewFrame = MirrorOsd.createRectangle( 0.63, 0.63, 0.72, 0.72, -1, new ResourceRef( MW_Mod:0x0054r ) );
						osd.vp.resize( 0.64, 0.64, 0.35, 0.35 );
						nav.ViewMap();
						MapZ1 = GPS_Min_Zoom;
						MapZ2 = GPS_Max_Zoom;

						GPS_Min_Zoom += 3;
						GPS_Max_Zoom += 4.5;

						MapStatus = 1;
					}
				}
			}
			else
			if( cmd >= CMD_SUSP_FL && cmd <= CMD_SUSP_MODE ) // All suspension buttons
			{
				if( player.car )
				{
					if( player.car.chassis )
					{
						//setMessage( cmd - 40 ); \\Text for bebuging

						if( ((Event)m).flags )	//press
							player.car.chassis.Hsuspension( 1, cmd - 40 );
						else	//release
							player.car.chassis.Hsuspension( 0, cmd - 40 );
					}
				}
			}
			else
			if( cmd == CMD_CRUISECONTROL )
			{
				int newCruise = 1-player.car.getCruiseControl();
				player.car.setCruiseControl( newCruise );
				if( newCruise )
				{
					setMessage( "Cruise control on" );


				}
				else
				{
					setMessage( "Cruise control off" );

				}
			}
			else
			if( cmd == CMD_CAMMOVE )
			{
				if( ((Event)m).flags )
				{	//press
					player.controller.user_Add( Input.AXIS_LOOK_UPDOWN,	ControlSet.MOUSE, 1,	-1.0f, 1.0f, -1.0f, 1.0f);
					player.controller.user_Add( Input.AXIS_LOOK_LEFTRIGHT,	ControlSet.MOUSE, 0,	-1.0f, 1.0f, -1.0f, 1.0f);
				}
				else
				{	//release
					player.controller.user_Del( Input.AXIS_LOOK_UPDOWN,	ControlSet.MOUSE, 1 );
					player.controller.user_Del( Input.AXIS_LOOK_LEFTRIGHT,	ControlSet.MOUSE, 0 );
				}
			} else

			if( cmd == CMD_CHANGECAM_TV )
			{
//				if( cameraMode != CAMMODE_TV )
//				{
					changeCamTV();
//				}
			} else
			if( cmd == CMD_CHANGECAM_INT )
			{
				changeCamInternal();
			} else
			if( cmd == CMD_CHANGECAM_EXT )
			{
				if (cameraMode != CAMMODE_FOLLOW)
				{
					changeCamFollow();
				}
			} else
			if( cmd == CMD_CHANGECAM_CHASE )
			{
				changeCamChase();
			} else
			if( cmd == CMD_CHANGECAM_INVCH )
			{
				changeCamInvChase();
			} else
			if( cmd == CMD_CHANGECAM_FREE )
			{
				if (cameraMode != CAMMODE_FOLLOW)
					changeCamFollow();
		
				changeCamFree();
//				enablePicInPic();
			} else
			if( cmd == CMD_CHANGECAMTARGET )
			{
				if (player.car)
				{
					int old_time = System.timeWarp(-1);
					System.timeWarp(0.0); // Pause

					Vector3 CarPos = new Vector3 (player.car.getPos());
					Ypr CarYpr = new Ypr (player.car.getOri());
					player.render.destroy(); // Driver destroy
					
					if( nav )
						nav.remMarker( mPlayer );

					if (GetCarStatus == 0)
					{
						releaseCar();	
						player.carlot.lockPlayerCar();
						player.carlot.saveCar( player.carlot.curcar );
						player.carlot.flushCars();

						GetCarStatus = 1;
					}
					else
					{
						player.car.destroy();
						player.car = null;
					}

					VehicleDescriptor nee = GameLogic.getVehicleDescriptor( VehicleType.VS_DEMO );
					player.car = new Vehicle( player, nee.id, nee.colorIndex, 1+Math.random(), 1+Math.random(), 1, 1 );
					
					player.car.setParent( map );
					player.controller.command( "controllable " + player.car.id() );
					player.car.setMatrix( CarPos, new Ypr(CarYpr.y, 0.0, 0.0) );

					player.render = new RenderRef( map, player.driverID, "player" );
					player.controller.command( "renderinstance " + player.render.id() );

					player.car.setDefaultTransmission();
					player.car.setDefaultSteeringHelp();

					//lastCamPos = new Vector3( 0, 3, 6);
					//lastCamPos.add( player.car.getPos() );
					changeCamTarget(player.car);
					changeCamFollow();// cameraPos );

					map.command( "obs_add " + player.car.id() );

					player.car.command( "reload");
					System.timeWarp( old_time );
					player.car.wakeUp();

					if (nav)
						mPlayer = nav.addMarker( player );
					//Color_Number = Math.random() * GameLogic.CARCOLORS.length;
					//player.car.command( "texture " + GameLogic.CARCOLORS[Color_Number] + " 1" );	
				}
			}
			else
			if( cmd == CMD_OSDONOFF )
			{
				osdEnabled = 1-osdEnabled;
				enableOsd( osdEnabled );
				if (MirrorStatus == 1)
					Mirror( osdEnabled );
			} 
			else
			if( cmd == CMD_CAMROTATE )
			{
				if( camRotate )
				{
					cam.command( "angle 0 0" );		//0.7853 = (2*pi)/8.0
				}
				else
				{
					cam.command( "angle 0 8.0 0.7853" );		//0.7853 = (2*pi)/8.0
				}

				camRotate = 1-camRotate;
			} else
			if( cmd == CMD_QUICKREPAIR )
			{
				//GameLogic.spendTime( 1*3600 );
				//super.refresh( GameLogic.getTime() );
				//renderer.command( "hide " + osd.getViewport().id());
				//refreshCamera();

				Ypr CarYpr = new Ypr (player.car.getOri());

				if (CarYpr.r > 1.3 || CarYpr.r < -1.3 || CarYpr.p > 1.3 || CarYpr.p < -1.3)
				{
					Vector3 CarPos = new Vector3 (player.car.getPos());
					player.car.setMatrix( CarPos, new Ypr(CarYpr.y, 0.0, 0.0) );
					player.car.command( "idle");
					player.car.wakeUp();
				}

				player.car.repair();
				player.car.command( "reload" );
			}
			else
			if( cmd == CMD_SIMPAUSE )
			{
				TimeTextStatus = 1; TimeTextWait = System.currentTime()+2;

				if ( System.timeWarp(-1.0) > 0.0 )
				{
					System.timeWarp(0.0);
					cam.command( "simulate 1" );
					TimeText.changeText( "Time: Pause" );
				}
				else
				{
					cam.command( "simulate 0" );
					TimeText.changeText( "Time: Normal" );
					System.timeWarp( 1.0 );
					if( camRotate )
						cam.command( "angle 0 10.0 0.7853" );		//0.7853 = (2*pi)/8.0
				}
			}
			else
			if( cmd == CMD_SIMSPEEDINC )
			{
				TimeTextStatus = 1; TimeTextWait = System.currentTime()+2;

				float t = 2.0*System.timeWarp(-1.0);
				if( t < 8.0 )
				{
					if( t == 0.0 )
						t = 1.0/512;
					System.timeWarp( t );
				}
					
				if( t == 1.0 )
				{
					cam.command( "simulate 0" );
					TimeText.changeText( "Time: Normal" );
				}
				else
				if( t > 1.0 )
				{
					cam.command( "simulate 0" );
					TimeText.changeText( "Time: x" + System.timeWarp(-1.0) );
				}
				else
				{
					cam.command( "simulate 1" );
					TimeText.changeText( "Time: x" + System.timeWarp(-1.0) );
				}
				
				if( camRotate )
				cam.command( "angle 0 10.0 0.7853" );		//0.7853 = (2*pi)/8.0
			} 
			else
			if( cmd == CMD_SIMSPEEDDEC )
			{
				TimeTextStatus = 1; TimeTextWait = System.currentTime()+2;

				float t = 0.5*System.timeWarp(-1.0);
				if (t < 1.0/512)
					t = 0.0;
				System.timeWarp(t);
				
				if( t == 0)
				{
					TimeText.changeText( "Time: Pause" );
				}
				else
				if( t == 1.0 )
				{
					cam.command( "simulate 0" );
					TimeText.changeText( "Time: Normal" );
				}
				else
				if( t > 1.0 )
				{
					cam.command( "simulate 0" );
					TimeText.changeText( "Time: x" + System.timeWarp(-1.0) );
				}
				else
				{
					cam.command( "simulate 1" );
					TimeText.changeText( "Time: x" + System.timeWarp(-1.0) );
				}

				if( camRotate )
					cam.command( "angle 0 10.0 0.7853" );		//0.7853 = (2*pi)/8.0
			} 
			else
			if( cmd == CMD_INGAMEMENU )
			{
				if( mc_active )
					osdCommand( CMD_MECHANIC );
				else
				if( pt_active )
					osdCommand( CMD_PAINT );
				else
				{
					if( im_active )
					{
						ingameMenu.hide();

						//hatha valtozott az ingamemenuben!!
						player.car.setDefaultTransmission();
						player.car.setDefaultSteeringHelp();
						player.car.setDefaultASR();
						player.car.setDefaultABS();

						//hatha valtozott a gpsmode?
						if(	nav )
							nav.changeMode( Config.gpsMode );


						//System.timeWarp(1.0);

						if( ingameMenu.reqTrackExit )
						{
							int spec;

							if( this instanceof ROCTrack )
							{
								if( !this.testMode )
								{
									spec = 1;
								}
							}

							if( spec )
								this.giveUpRace();
							else
								GameLogic.changeActiveSection( parentState );
						}
					}
					else
					{
						//System.timeWarp(0.0);
						ingameMenu.show();
						if( cam && cam.id() )
							ingameMenu.setActiveCamera( cam );
					}

					im_active=1-im_active;
				}
			}
			else
			if( cmd == CMD_EXIT )
			{
				if( mc_active )
					osdCommand( CMD_MECHANIC );

				if( pt_active )
					osdCommand( CMD_PAINT );

				if( im_active )
					osdCommand( CMD_INGAMEMENU );

				GameLogic.changeActiveSection( parentState );
			}
			else
			if( cmd == CMD_REPAIR )
			{
				if( RepairStatus == 0 )
				{
					System.timeWarp(0.0);
					enableOsd(0);
					mechanic.filterInventory( 0,0,0 );
					mechanic.show();
					cam.command( "look " + player.car.id() + " 0,0,0 0,0,0 0.2" );
					cam.command( "move " + player.car.id() + " 0,0,0 3.5" );
					cam.command( "dist 1.0 10.0");
					cam.command( "smooth 0.05 0.5");
					cam.command( "simulate 1" );
					Input.cursor.addHandler(this);	//kivancsiak vagyunk ra, mit csinal az eger
					RepairStatus = 1;
				}
				else
				if( RepairStatus == 1 )
				{
					mechanic.hide();
					painter.show();

					RepairStatus = 2;
				}
				else
				if( RepairStatus == 2)
				{
					RepairStatus = 0;

					mechanic.hide();
					painter.hide();

					player.controller.command( "camera" + cam.id() );
					System.timeWarp(1.0);
					painter.hide();
					enableOsd(1);
				}
			}
			else
			if( cmd == CMD_MECHANIC )
			{
				if( mc_active )
				{
					cam.command( "dist 2.5 10.0");
					cam.command( "smooth 0.5 0.5");
					cam.command( "force 1.6 0.4 -0.4" );
					cam.command( "torque 0.05" );
					player.controller.command( "camera" + cam.id() );

					Input.cursor.remHandler(this);	//kivancsiak vagyunk ra, mit csinal az eger
					player.car.command( "start" );	//release
					mechanic.hide();
					mechanic.filterInventory( 1,1,1 );
					enableOsd(1);
				}
				else
				{
					enableOsd(0);
					mechanic.filterInventory( 0,0,0 );
					mechanic.show();
					cam.command( "look " + player.car.id() + " 0,0,0 0,0,0 0.2" );
					cam.command( "move " + player.car.id() + " 0,0,0 3.5" );
					cam.command( "dist 2.5 4.6");
					cam.command( "smooth 0.05 0.5");
					player.car.command( "stop" );	//grab
					Input.cursor.addHandler(this);	//kivancsiak vagyunk ra, mit csinal az eger
				}

				mc_active=1-mc_active;
			}
			else
			if( cmd == CMD_PAINT )
			{
				if( pt_active )
				{
					cam.command( "dist 2.5 10.0");
					cam.command( "smooth 0.5 0.5");
					cam.command( "force 1.6 0.4 -0.4" );
					cam.command( "torque 0.01" );
					player.controller.command( "camera" + cam.id() );
					player.car.command( "start" );	//release
					painter.hide();
					enableOsd(1);
				}
				else
				{
					enableOsd(0);

					painter.show();
					cam.command( "look " + player.car.id() + " 0,0,0 0,0,0 0.2" );
					cam.command( "move " + player.car.id() + " 0,0,0 3.5" );
					cam.command( "dist 2.5 4.6");
					cam.command( "smooth 0.05 0.5");
					player.car.command( "stop" );	//grab
				}

				pt_active=1-pt_active;
			}

		}
	}

	public void osdCommand( int cmd )
	{
		mp.putMessage( new Event( cmd ) );
	}

	public void enableOsd( int enable )
	{
		if( enable )
		{
			osdCounter++;
			if( osdCounter == 1 )	// 0 -> 1
			{
				player.showOsd();
				if( nav )
					nav.show();
				//osd.show(0);	//csak screenshotozashoz!!
			}
		}
		else
		{
			osdCounter--;
			if( osdCounter == 0 )	// 1 -> 0
			{
				player.hideOsd();
				if( nav )
					nav.hide();
				//osd.hide(0);	//csak screenshotozashoz!!
			}
		}
	}
}

