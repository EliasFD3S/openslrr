package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.render.osd.dialog.*;	//Text
import java.sound.*;

import parts:part.root.BodyPart.*;

//Track kibovitese rendorrel, botokkal

// OpenSLRR (#765): a city's scene: the garage spawn points of each club, the
// night race scenery (the parked cars and the crowd along the start and the
// finish, the finish arrow, the start trigger), the camera kept while a night
// race is watched, and the city sounds. City extends it with the races, the
// police and the events; a city (Valocity) extends City.
public class CityScene extends Track
{

	final static int		GREEN_ARROW = frontend:0x0070r;
    Vector3[]	posGarage = new Vector3[GameLogic.CLUBS];
    Ypr[]		oriGarage = new Ypr[GameLogic.CLUBS];
    RenderRef               finishObject;
	GameRef					nrcameraTarget;
	Vector3					pS, pF, dirS, dirF;
	Ypr						oriS, oriF;
	ResourceRef[]			fakers;
	ParkingCar[]			parkingCars;
	RenderRef[]				nrMen;
	Animation[]				nrMenAnim;
	float					yawNudge = 0.2;
	float					posNudge = 0.3;
	int						nrcameraMode_before;
	int						backupCam;
	public void backupCamera()	//before watch/participate night race
	{
		if( !backupCam )
		{
			backupCam = 1;

			nrcameraMode_before = cameraMode;
			nrcameraTarget = cameraTarget;
		}
	}

	public void restoreCamera()	//when leaving night race
	{
		if( backupCam )
		{
			backupCam = 0;

			cameraTarget = nrcameraTarget;
			cameraMode = nrcameraMode_before;
			if (cameraMode == CAMMODE_FOLLOW)
				changeCamFollow();
			else
			if (cameraMode == CAMMODE_INTERNAL)
				changeCamInternal();
			else
			if (cameraMode == CAMMODE_TV)
				changeCamTV();
			else
				changeCamFollow();	//default

/*
			Vector3 camPos = new Vector3( dirS );
			camPos.mul( -18.0 );
			camPos.y+=5;
			camPos.add( pS );
			cam.setMatrix( camPos, oriS );
			cam.command( "look " + player.car.id() + " 0,0,0 0,0,0 0.2" );
			cam.command( "move " + player.car.id() + " 0,0,0 3.5" );
*/
		}
	}

	// The night race scenery at the start (pS) and the finish (pF): parked
	// cars and people on both sides of the street, the finish arrow and the
	// start trigger.
	public void createNightRaceScenery()
	{
		fakers = new ResourceRef( cars:0x0027r ).getChildNodes();

		parkingCars = new ParkingCar[20];
		int np = 0;

		nrMen = new RenderRef[20];
		nrMenAnim = new Animation[20];
		int nm = 0;

		float halfStreetWidth = 8;
		float parkingYaw = 0.7;
		Vector3[] alignedPos;

		alignedPos = map.alignToRoad( pS );
		pS = new Vector3( alignedPos[ 0 ] );
		alignedPos = map.alignToRoad( pF );
		pF = new Vector3( alignedPos[ 0 ] );

		int[] manID = new int[6];
		manID[ 0 ] = humans:0x002fr;
		manID[ 1 ] = humans:0x0030r;
		manID[ 2 ] = humans:0x0031r;
		manID[ 3 ] = humans:0x0032r;
		manID[ 4 ] = humans:0x0033r;
		manID[ 5 ] = humans:0x0034r;

		int[] manAnimID = new int[6];
		manAnimID[ 0 ] = humans:0x0014r;
		manAnimID[ 1 ] = humans:0x001br;
		manAnimID[ 2 ] = humans:0x007dr;
		manAnimID[ 3 ] = humans:0x007er;
		manAnimID[ 4 ] = humans:0x0017r;
		manAnimID[ 5 ] = humans:0x007fr;

		Vector3 spacin, sideoffs, botPos;
		Ypr oriCars;
		RenderRef rr;
		
		//starthoz
		alignedPos = map.alignToRoad( pS );
		alignedPos[ 1 ].normalize();

		spacin = new Vector3( alignedPos[ 1 ] );
		spacin.mul( 2.5 );

		sideoffs = new Vector3( alignedPos[ 1 ] );
		sideoffs.y = 0;	//lejtos utcan gaz: egyik oldalt belenyomja, masikon levegobe logatja a cuccost
		sideoffs.mul( halfStreetWidth );
		sideoffs.rotate( new Ypr(1.57,0.0,0.0) );

		for( int i=0; i<5; i++ )
		{
			float	pNudge, yNudge;
			int		idx;
			int		colorSeed;
			int		man;

			pNudge = (Math.random()*2-1)*posNudge;
			yNudge = (Math.random()*2-1)*yawNudge;
			idx = Math.random()*fakers.length;
			colorSeed = Math.random()*12345;

			botPos = new Vector3( alignedPos[ 0 ] );
			botPos.add( sideoffs );
			oriCars = new Ypr( alignedPos[ 1 ] );
			oriCars.y -= parkingYaw + yNudge;
			parkingCars[ np++ ] = new ParkingCar( map, fakers[idx], botPos, oriCars, colorSeed );

			botPos.add( spacin );
			man = Math.random()*manID.length;
			nrMen [nm] = new RenderRef( map, manID[ man ], "tesztmen" );
			nrMenAnim[nm] = new Animation( nrMen[nm], new ResourceRef(manAnimID[ man ]) );
			nrMenAnim[nm].setSpeed( 0.5+Math.random() );
			nrMenAnim[nm].loopPlay();
			oriCars.y+=Math.PI;
			nrMen [nm].setMatrix( botPos, oriCars );
			oriCars.y-=Math.PI;
			nm++;



			pNudge = (Math.random()*2-1)*posNudge;
			yNudge = (Math.random()*2-1)*yawNudge;
			idx = Math.random()*fakers.length;
			colorSeed = Math.random()*12345;

			botPos = new Vector3( alignedPos[ 0 ] );
			botPos.sub( sideoffs );
			oriCars = new Ypr( alignedPos[ 1 ] );
			oriCars.y += parkingYaw + yNudge;
			parkingCars[ np++ ] = new ParkingCar( map, fakers[idx], botPos, oriCars, colorSeed );

			botPos.add( spacin );
			man = Math.random()*manID.length;
			nrMen [nm] = new RenderRef( map, manID[ man ], "tesztmen" );
			nrMenAnim[nm] = new Animation( nrMen[nm], new ResourceRef(manAnimID[ man ]) );
			nrMenAnim[nm].setSpeed( 0.5+Math.random() );
			nrMenAnim[nm].loopPlay();
			oriCars.y+=Math.PI;
			nrMen [nm].setMatrix( botPos, oriCars );
			oriCars.y-=Math.PI;
			nm++;

			alignedPos[ 0 ].add( spacin );
			alignedPos[ 0 ].add( spacin );
			alignedPos = map.alignToRoad( alignedPos[ 0 ] );
			alignedPos[ 1 ].normalize();
		}


		//finishbe
		alignedPos = map.alignToRoad( pF );
		alignedPos[ 1 ].normalize();

		spacin = new Vector3( alignedPos[ 1 ] );
		spacin.mul( 2.5 );

		sideoffs = new Vector3( alignedPos[ 1 ] );
		sideoffs.y = 0;	//lejtos utcan gaz: egyik oldalt belenyomja, masikon levegobe logatja a cuccost					sideoffs.mul( halfStreetWidth );
		sideoffs.mul( halfStreetWidth );
		sideoffs.rotate( new Ypr(1.57,0.0,0.0) );

		for( int i=0; i<5; i++ )
		{
			float	pNudge, yNudge;
			int		idx;
			int		colorSeed;
			int		man;

			pNudge = (Math.random()*2-1)*posNudge;
			yNudge = (Math.random()*2-1)*yawNudge;
			idx = Math.random()*fakers.length;
			colorSeed = Math.random()*12345;

			botPos = new Vector3( alignedPos[ 0 ] );
			botPos.add( sideoffs );
			oriCars = new Ypr( alignedPos[ 1 ] );
			oriCars.y -= parkingYaw + yNudge;
			parkingCars[ np++ ] = new ParkingCar( map, fakers[idx], botPos, oriCars, colorSeed );

			botPos.add( spacin );
			man = Math.random()*4;
			nrMen [nm] = new RenderRef( map, manID[ man ], "tesztmen" );
			nrMenAnim[nm] = new Animation( nrMen[nm], new ResourceRef(manAnimID[ man ]) );
			nrMenAnim[nm].setSpeed( 0.5+Math.random() );
			nrMenAnim[nm].loopPlay();
			oriCars.y+=Math.PI;
			nrMen [nm].setMatrix( botPos, oriCars );
			oriCars.y-=Math.PI;
			nm++;

			pNudge = (Math.random()*2-1)*posNudge;
			yNudge = (Math.random()*2-1)*yawNudge;
			idx = Math.random()*fakers.length;
			colorSeed = Math.random()*12345;

			botPos = new Vector3( alignedPos[ 0 ] );
			botPos.sub( sideoffs );
			oriCars = new Ypr( alignedPos[ 1 ] );
			oriCars.y += parkingYaw + yNudge;
			parkingCars[ np++ ] = new ParkingCar( map, fakers[idx], botPos, oriCars, colorSeed );

			botPos.add( spacin );
			man = Math.random()*4;
			nrMen [nm] = new RenderRef( map, manID[ man ], "tesztmen" );
			nrMenAnim[nm] = new Animation( nrMen[nm], new ResourceRef(manAnimID[ man ]) );
			nrMenAnim[nm].setSpeed( 0.5+Math.random() );
			nrMenAnim[nm].loopPlay();
			oriCars.y+=Math.PI;
			nrMen [nm].setMatrix( botPos, oriCars );
			oriCars.y-=Math.PI;
			nm++;

			alignedPos[ 0 ].add( spacin );
			alignedPos[ 0 ].add( spacin );
			alignedPos = map.alignToRoad( alignedPos[ 0 ] );
			alignedPos[ 1 ].normalize();
		}

		finishObject = new RenderRef( map, GREEN_ARROW, "finishObject" );
		finishObject.setMatrix( new Vector3( pF.x, pF.y + 3.0, pF.z ), null );

		addTrigger( pS, null, Marker.RR_START, "event_handlerNrStart", 13, "night race start trigger" );
	}

	public void clearNightRaceScenery()
	{
		parkingCars = null;
		nrMen = null;
		fakers = null;
	}

	// The city sounds (car idle and gear changes, the police siren).
	public void cacheCityResources()
	{
		new SfxRef( sound:0x0001r ).cache(); //def idle
		new SfxRef( sound:0x0002r ).cache(); //def down
		new SfxRef( sound:0x0003r ).cache(); //def up
		new SfxRef( sound:0x0016r ).precache(); //police siren
	}
}
