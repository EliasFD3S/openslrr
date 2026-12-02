# Video formats and the boot-intro playlist

## Boot-intro playlist (`Data\FMV\intros.txt`)

`video_fmv_play_boot_intros` plays the intros after the engine starts. Modders
can change them with an optional text file in the game root:

```
<game root>\Data\FMV\intros.txt
```

The location follows the stock movies (`Data\FMV\Activision.avi`, `Invictus.avi`,
`StreetLegal.avi`), which the host resolves under the game root (`--root` /
`SLRR_GAME_ROOT`); Windows file names are case-insensitive, so `intros.txt` and
`Intros.TXT` both work.

| Situation | Result |
| --- | --- |
| File does not exist (or cannot be read) | the three stock intros play, as before |
| File exists but has no entries (empty, blanks, comments only) | no intros |
| File lists movies | exactly those, in file order; repeats play twice; drop, add or reorder freely |

Format, one movie per line:

- Path is relative to `Data\FMV` (`/` or `\` both accepted, sub-folders allowed).
  To keep the stock intros, list `Activision.avi`, `Invictus.avi`, `StreetLegal.avi`.
- Blank lines are ignored; lines starting with `#`, `;` or `//` are comments
  (whole line only, there are no trailing comments).
- UTF-8 BOM, CRLF and LF are accepted. Lines are trimmed.
- Absolute paths, drive letters, `..` segments and directory names are rejected
  and counted in the `[fmv] intro playlist` log line.
- A listed file that is missing or cannot be opened is skipped (`[fmv] missing`).
- ESC skips one intro, as before. Parser: `include/slrr/intro_playlist.hpp`,
  test `tests/test_intro_playlist.cpp`.

Example:

```
# my mod
MyStudio.avi
Invictus.avi
```

## Supported movie formats

`video_fmv_open` tries these in order (`src/platform/video_fmv.cpp`):

1. **Built-in Cinepak** (`video_cinepak.cpp`): AVI (RIFF `AVI `, OpenDML `AVIX`
   continuation) with a `cvid` video stream up to 4096x4096. Audio must be PCM
   (8-bit unsigned or 16-bit signed little-endian); other audio formats play silently.
   Needs no VLC and no system codec; this is the format of every stock movie.
2. **LibVLC** (64-bit builds, `video_fmv_vlc.cpp`): any other container/codec VLC 3.x
   decodes, e.g. H.264/AAC in MP4. Requires **VLC 3.x x64**: the standard VideoLAN
   folder, or `SLRR_VLC_DIR` pointing at the folder with `libvlc.dll`,
   `libvlccore.dll` and `plugins`. Audio is played by VLC.
3. **AVIFile** (system VFW codecs; boot intros use this non-exclusive path), then
   **DirectShow** (a Sample Grabber graph for textured playback, or an exclusive
   window for the full-screen mode). These depend on codecs installed on the
   player's Windows; 64-bit Windows ships none for Cinepak.

Practical advice: ship Cinepak AVI with PCM audio if the mod must work without
any extra installation; otherwise document the VLC 3.x requirement. Non-Windows
builds do not play movies. Verified by reading the code, not by playing files.
