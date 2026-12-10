package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.sound.*;
import java.render.osd.dialog.*; //Dialog Window

// OpenSLRR (#765): the Test Track's scene: its map entry (the statics
// MapRegistry lists), the ground and navigator, the places on the track
// (exit, Weight Challenge, elevator, police) and the objects Miran's
// Destruction Tools put there (triggers, markers, elevator meshes and their
// physics boxes, lamp positions). TestTrack extends it with the tests and
// challenges.
public class TestTrackScene extends Track
{

	final static String MapName = "Test Track";
	final static String MapDescription = "\n It is default game's Test Track with Miran's Destruction Tools 1.0 \n \n \n There You can test Your car acceleration, handling etc, take a part in The Weight Challenge, get some damge using Elevator or simply: take a ride.";
	final static String MapAuthor = "Authors: Invictus & Miran";
	final static ResourceRef MapImage = new ResourceRef(MW_Mod:0x0032r);
	final static float	TS_Version = 1.0;
	Vector3 posExit = new Vector3( 189.2, -3.8, -1417.0 );
//	Vector3 posExit = new Vector3( -200, 0.0, 90);
//	Vector3 posExit = new Vector3( -233, 0, -30);
	Ypr		oriExit = new Ypr( 2.88, 0.05, 0.0 );
	Vector3 WCH_Start = new Vector3( 251.5, 1.5, -558);
	Vector3 Elevator_Pos = new Vector3( -233, -0.8, -12);
	Vector3 PolicePos = new Vector3( 14, 0, -1128);
	RenderRef	WMarker, WMarkerF, Elevator_Platform, Elevator_Arm, Light1, Light2, Light3, Light4;
	PhysicsRef	PlatformB = new PhysicsRef(), Platform = new PhysicsRef(), Arm = new PhysicsRef();
	Vector3		WeightSFXpos = new Vector3(0,0,0), MarkerVector = new Vector3 (WCH_Start), ElevatorPlatformVectorSub = new Vector3 (Elevator_Pos),ElevatorPlatformVector = new Vector3 (Elevator_Pos), ElevatorArmVector = new Vector3 (Elevator_Pos), PlatformBPhysVector = new Vector3(Elevator_Pos), PlatformPhysVector = new Vector3(Elevator_Pos), ArmPhysVector = new Vector3(Elevator_Pos), ElevatorMarkerVector = new Vector3(Elevator_Pos), Light1Pos = new Vector3(Elevator_Pos), Light2Pos = new Vector3(Elevator_Pos), Light3Pos = new Vector3(Elevator_Pos), Light4Pos = new Vector3(Elevator_Pos), CarVector;
	Ypr			CarYpr = new Ypr ( 0.0, 0.0, 0.0), ElevatorPlatformYpr = new Ypr ( 0.0, 0.0, 0.0), ElevatorPhysYpr = new Ypr ( 0.0, 0.0, 0.0), ElevatorPhysBYpr = new Ypr ( 0.0, 0.0, 0.0);
	Pori		PlatformPhysPori, PlatformBPhysPori;
	final static RenderRef	GMarker;
	Vector3[]	EPPhysPos = new Vector3[18];
	PhysicsRef	EPPhys1 = new PhysicsRef(), EPPhys2 = new PhysicsRef(), EPPhys3 = new PhysicsRef(), EPPhys4 = new PhysicsRef(), EPPhys5 = new PhysicsRef(), EPPhys6 = new PhysicsRef(), EPPhys7 = new PhysicsRef(), EPPhys8 = new PhysicsRef(), EPPhys9 = new PhysicsRef(), EPPhys10 = new PhysicsRef(), EPPhys11 = new PhysicsRef(), EPPhys12 = new PhysicsRef(), EPPhys13 = new PhysicsRef(), EPPhys14 = new PhysicsRef(), EPPhys15 = new PhysicsRef(), EPPhys16 = new PhysicsRef(), EPPhys17 = new PhysicsRef(), EPPhys18 = new PhysicsRef();
	public TestTrackScene()
	{
		map = new GroundRef( maps.test_track:0x00000001r );
		nav = new Navigator( -5.317-2.64, -15.996, 2.64, maps.test_track.smallmap:0x00000001r, maps.test_track.smallmap:0x00000002r, maps.test_track.smallmap:0x00000005r, 6, 8, 10 );	
	}

	// The track's objects: the triggers and their markers, the Weight
	// Challenge marker, the elevator (arm, platform and their physics boxes)
	// and its lamp positions.
	public void createSceneObjects()
	{
		if (player.club == 2)
		{
			GMarker	= new RenderRef( frontend:0x0073r );
		}
		else
		if (player.club == 1)
		{
			GMarker	= new RenderRef( frontend:0x005Fr );
		}
		else
			GMarker	= new RenderRef( frontend:0x005br );

		addTrigger( new Vector3(PolicePos), null, null, "Police_Trigger", 15.0, "trigger" );
		addTrigger( new Vector3(WCH_Start), null, new RenderRef(DestructionTools:0x0022r), "Weight_Challenge_Trigger", 1.5, "trigger" );
		addTrigger( new Vector3(Elevator_Pos), null, new RenderRef(DestructionTools:0x0086r), "Elevator_Trigger", 2.0, "trigger" );
		addTrigger( new Vector3(193, -4.5, -1427), null, GMarker, "Exit_Trigger", 3.0, "trigger" );
		
		WMarker = new RenderRef( map, DestructionTools:0x0024r, "3D marker" );
		WMarker.setMatrix( new Vector3 (MarkerVector), null );
		WMarkerF = new RenderRef( map, DestructionTools:0x0026r, "3D marker frame" );
//		Animation, but I can't export animate meshes ;/
		/*Animation WMarker_Anim = new Animation( WMarker, new ResourceRef(DestructionTools:0x0025r) );
		WMarker_Anim.setSpeed( 10.0 );
		WMarker_Anim.loopPlay();*/
		
		Elevator_Arm = new RenderRef( map, DestructionTools:0x0033r, "Elevator's arm" );
		Elevator_Arm.setMatrix( new Vector3 (ElevatorArmVector), null );
		Arm.createBox( map, 1.135, 72.847, 1.135, "Arm physic" );
		ArmPhysVector.y -= 36.549;
		Arm.setMatrix(new Vector3(ArmPhysVector), null );	
		
		Elevator_Platform = new RenderRef( map, DestructionTools:0x0031r, "Elevator's platform" );//31
		Elevator_Platform.setMatrix( new Vector3 (ElevatorPlatformVector), null );
		Platform.createBox( map,  3.986, 0.01/*0.429*/, 9.850,  "Platform Top physic" );
		Platform.createBox( map,  3.986, 0.02, 9.850,  "Platform Top physic" );
		PlatformPhysVector.y += 1.0;//0.75;
		Platform.setMatrix(new Vector3(PlatformPhysVector), null );

		PlatformB.createBox( map,  3.986, 0.01, 9.850,  "Platform Bottom physic" );
		PlatformB.createBox( map,  3.986, 0.02, 9.850,  "Platform Bottom physic layer 2" );
		PlatformBPhysVector.y += 0.40;
		PlatformB.setMatrix(new Vector3(PlatformBPhysVector), null );

		EPPhys1.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys2.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys3.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys4.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys5.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys6.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys7.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys8.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys9.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys10.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys11.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys12.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys13.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys14.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys15.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys16.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys17.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );
		EPPhys18.createBox( map,  0.2, 0.01, 9.850,  "Platform Rotate physic" );

		EPPhys1.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys2.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys3.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys4.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys5.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys6.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys7.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys8.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys9.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys10.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys11.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys12.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys13.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys14.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys15.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys16.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys17.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track
		EPPhys18.setMatrix(new Vector3(0.0, -1000, 0.0), null ); // Place it under track

		new SfxRef( DestructionTools:0x0081r ).cache(); //def weight hit

// Lights on elevator positions config:
		Light1Pos.x += 1.92;	Light1Pos.y += 1;	Light1Pos.z += 4.92;
		Light2Pos.x += 1.92;	Light2Pos.y += 1;	Light2Pos.z -= 4.92;
		Light3Pos.x -= 1.92;	Light3Pos.y += 1;	Light3Pos.z += 4.92;
		Light4Pos.x -= 1.92;	Light4Pos.y += 1;	Light4Pos.z -= 4.92;
	}
}
