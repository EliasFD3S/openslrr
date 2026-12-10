package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.render.*;
import java.render.osd.*;
import java.sound.*;

// Flat Test's logic (#765): free driving, nothing more. The place is
// Flat_Test_TrackScene; the RPK's script entry names this class.
public class Flat_Test_Track extends Flat_Test_TrackScene
{
	public Flat_Test_Track()
	{
	}

	public void enter( GameState prev_state )
	{
		Frontend.loadingScreen.show();
		GfxEngine.flush();

		super.enter( prev_state );
	}

	public void exit( GameState next_state )
	{
		super.exit( next_state );
	}
}
