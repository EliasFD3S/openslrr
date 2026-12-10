package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.render.*;	//Text
import java.render.osd.*;	//Text
import java.render.osd.dialog.*;	//Text
import java.sound.*;

// OpenSLRR (#765): the Race of Champions track's scene: the ground and
// navigator, the fence triggers around the race area, the start and finish
// places, the crowd along them and the camera placement. ROCTrack extends it
// with the race.
public class ROCTrackScene extends Track
{

	Trigger[]	fence;
	Vector3			startPos;
	Ypr				startOri;
	Vector3			finishPos;
	RenderRef[]		rocMen = new RenderRef[40];
	Animation[]		rocMenAnim = new Animation[40];
	int				nRocMen;
	public ROCTrackScene()
	{
		map = new GroundRef( maps.ROC_track:0x00000001r );
		nav = new Navigator( -17.1137, -26.6, 4.9404, maps.ROC_Track.smallmap:0x00000001r, maps.ROC_Track.smallmap:0x00000002r, maps.ROC_Track.smallmap:0x00000005r, 8, 8, 8 );

		fence = new Trigger[4];

		fence[0] = new Trigger( map, null, new Vector3( 520, 0, -1371 ), 2000, 300, 1, "fence 0" );
		fence[1] = new Trigger( map, null, new Vector3( 108, 0,   504 ), 2000, 300, 1, "fence 1" );
		fence[2] = new Trigger( map, null, new Vector3(-366, 0,  -436 ), 1, 300, 2000, "fence 2" );
		fence[3] = new Trigger( map, null, new Vector3( 817, 0,  -436 ), 1, 300, 2000, "fence 3" );

        addNotification( fence[0].trigger, EVENT_TRIGGER_ON, EVENT_SAME, null, "event_handlerRocFence" );
        addNotification( fence[1].trigger, EVENT_TRIGGER_ON, EVENT_SAME, null, "event_handlerRocFence" );
        addNotification( fence[2].trigger, EVENT_TRIGGER_ON, EVENT_SAME, null, "event_handlerRocFence" );
        addNotification( fence[3].trigger, EVENT_TRIGGER_ON, EVENT_SAME, null, "event_handlerRocFence" );
	}

	public void placeMen( Vector3 pos, float yaw )
	{
		int man;
		Vector3 rand;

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

		Vector3 spacin = new Vector3( 1.0, 0, 0 );
		spacin.rotate( new Ypr(yaw+1.57,0.0,0.0) );

		Vector3 sideoffs = new Vector3( 7.2, 0, 0 );
		sideoffs.rotate( new Ypr(yaw,0.0,0.0) );

		Ypr manOri = new Ypr( yaw+1.57, 0, 0 );

		Vector3 manPos = new Vector3( pos );

		for( int i = 0; i < 10; i++)
		{
			rand = new Vector3( Math.random() - 0.5, 0, 0 );
			rand.rotate( new Ypr(yaw,0.0,0.0) );
			manPos.add( rand );
			manPos.sub( sideoffs );
			man = Math.random() * manID.length;
			rocMen [nRocMen] = new RenderRef( map, manID[ man ], "tesztmen" );
			rocMenAnim[nRocMen] = new Animation( rocMen[nRocMen], new ResourceRef(manAnimID[ man ]));
			rocMenAnim[nRocMen].setSpeed( 0.5+Math.random() );
			rocMenAnim[nRocMen].loopPlay();
			rocMen [nRocMen].setMatrix( manPos, manOri );
			nRocMen++;
			manPos.add( sideoffs );
			manPos.sub( rand );

			manOri.y -= Math.PI;
			rand = new Vector3( Math.random() - 0.5, 0, 0 );
			rand.rotate( new Ypr(yaw,0.0,0.0) );
			manPos.add( rand );
			manPos.add( sideoffs );
			man = Math.random() * manID.length;
			rocMen [nRocMen] = new RenderRef( map, manID[ man ], "tesztmen" );
			rocMenAnim[nRocMen] = new Animation( rocMen[nRocMen], new ResourceRef(manAnimID[ man ]));
			rocMenAnim[nRocMen].setSpeed( 0.5+Math.random() );
			rocMenAnim[nRocMen].loopPlay();
			rocMen [nRocMen].setMatrix( manPos, manOri );
			nRocMen++;
			manPos.sub( sideoffs );
			manPos.sub( rand );
			manOri.y += Math.PI;

			rand = new Vector3( spacin );
			rand.mul( Math.random()*1.0+0.8 );
			manPos.add( rand );
		}
	}

	public void moveCamera( Vector3 p, Ypr o )
	{
		Vector3 cur = cam.getPos();
		cur.sub( p );

		if( cur.length() > 10 )
			cam.setMatrix( p, o );
	}
}
