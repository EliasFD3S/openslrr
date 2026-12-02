package java.io;

// OpenSLRR (#534): the packs the loaded career refers to that this game root
// lacks, for example a car whose mod was removed. Such a car or part still
// loads (as an unresolved resource) and saving the career keeps its pack path
// and id, so restoring the pack brings it back. The list starts again when
// the next career loads (GameLogic.load) and also covers the car files read
// after it.
public class CareerPacks
{
	public static native int	missingCount();
	public static native String	missing( int i );	// game-relative pack path; null out of range
}
