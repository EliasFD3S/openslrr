# Resources, audio and video: issue notes

Verified notes on SCX/RPK/RPAK parsing, resource caches, audio voices and
video playback, moved from the knowledge base.

## Resource discovery on different filesystems (#55)

The pack index used directory enumeration order to assign IDs. On Linux
and macOS that order depended on the volume. A reused index could also
expose unrequested add-ons after a game-root change because the reachability
flags still referred to the old numeric pack IDs.

`RpkIndex::open_all` sorts by case-insensitive path components before assigning
IDs and keeps the original path for disk reads. Basename lookup accepts
mixed-case RPK extensions. `set_root` clears the previous reachability flags,
and the child cache uses the epoch from before its snapshot so a concurrent
name lookup can invalidate it. `resource_cache` exercises two installations,
mixed-case names, nested packs, late dependencies and 1,024 pack streams.

The MWM scripts pass directories with a final backslash to `System.rpkScan`.
Joining a filename on POSIX added a second separator. The disk lookup
succeeded but the key differed from the one created by `open_all`. On a
patched 2.2.1 MWM copy, Linux parsed 126 packs from 81 files. The three
startup child lists contained 10, 50 and 14 entries, including duplicate
cars and maps.

`norm_key` now collapses repeated internal separators, keeping an initial
UNC pair and leaving the stored path intact. Linux and Windows both
parsed 81 packs and returned 9, 26 and 13 children. The `resource_cache`
test rescans an add-on through the native, checks the original ID and
generation, and resolves an older mixed-separator path in the presence
of another pack with the same basename.

Absolute paths inside the game and paths with `./` components also
refer to the indexed pack. Compare the whole game-root prefix before
folding game-relative names. On POSIX, preserve the case of external
host paths so two installations can differ by case. `resource_cache`
checks both opening orders, a sibling with the same text prefix and
the payload read after registration with backslashes.

The POSIX spelling cache used only directory modification times. A tool
that restored the time after writing a class could leave a cached miss
or an obsolete match. Cache settled directories using device, inode and
change time. Scan recent directories for each requested name, since two
edits can share a timestamp. Exact names win. For other matches choose
the lexicographically first spelling. `game_path` checks creation,
case collisions, rename and removal with a fixed modification time.

The opt-in game tests also used literal paths for some stock files.
Renaming `cars` to `Cars` on Linux made both stock opponents fail the
ROC spline check even though the game loaded it. The tests now use the
same resolver as the game. All 25 programs passed with varied case in
the stock car, frontend, font, map, object and script paths. The optional
Tsukuba add-on was absent.

The shared Cinepak path decodes AVI frames and mixes PCM audio on every
desktop. `video_safety` constructs silent RIFF fixtures with stereo 16-bit
and odd-length mono 8-bit PCM. The suite checks cancellation, looping,
malformed frames, end-of-stream handling and mixer cleanup.

## Asset bounds checks (#91, #92)

SCX v3 validates all three face indices against the current material group's
vertex count before appending indices. Validation also runs for metadata reads;
an index referencing vertices in a later group is invalid even when the final
mesh would contain that index. Invalid geometry is marked not-ok with an error.

matrixdata_read checks declared keys against remaining bytes (eight floats per
key) before resizing times or track channels. This prevents allocation driven
by an unsupported key declaration. Existing quaternion/time/name checks remain.
These are parser corrections, not changes to deformation or animation behavior.

Release x64 build passes. Five deterministic fixtures exercise valid multi-group
SCX, an out-of-range local index, an index into a later group, truncated keys
with no channel allocation, and a valid named animation. Main 933cf0a: 2 pass /
3 fail; corrected: 5 pass / 0 fail. Evidence: assets/validation/asset-bounds.
Run `./scripts/run_save_io_tests.ps1 -Suite asset_bounds`; add
`-BaselineRef 933cf0a` to reproduce. Generated fixtures do not alter game assets
or saves. Knowledge-reference check: 219 references, zero errors.
In-game visual regression testing remains pending; these fixes are most directly
validated with malformed fixtures, not normal driving.

## Issues #107 / #94: RPK reads and index-scoped cache lifetime

`src/resources/rpk_index.cpp:RpkIndex::read_payload` reuses at most 64 lazily
opened pack streams in an LRU under a mutex, reopening evicted packs on demand.
Text/ICFG descriptors are cached by canonical full RID; large binary map
payloads are not retained as another resident copy. `payload_props` parses all text keys once under its own lock
and caches ordered repeated values, including negative key lookups. Empty
read failures are retried. Unscoped ids retain last-pack-wins resolution.
TOC lookups hash the low 16-bit local id directly (first matching TOC entry),
removing the linear fallback for misses. Dependency slots and host pack ids
remain separate. Cached descriptors are snapshots for the index lifetime;
editing a pack on disk requires rebuilding/rebinding the index.

`RpkIndex::set_root` clears packs, descriptor caches and open streams when
the root changes. A monotonic generation changes on root/pack registration
and distinguishes even index objects recreated at the same address.
`src/resources/script_cfg.cpp:frontend_cache` keys frontend pack/CFG state
by index identity and generation. `scene_instances_set_resources` also
clears shadow metadata, and `character_forget_all` clears skeleton/clip
caches as well as live characters. The active RPK pointer is cleared when
its owning index is destroyed; destroying another index does not clear it.
Root/index mutation must occur at a quiescent point after stopping preload
readers, followed by scene rebinding. Concurrent readers are supported;
concurrent root replacement and live-world RID migration are not added.

Validation: Release host compiles. The resource_cache suite creates two
isolated miniature RPAKs and frontend CFGs. Eight readers execute 1,600
property queries: instrumentation reports one payload disk read and one RSD
parse. Tests also verify key case/comments, repeated texture order, local/
qualified ids and misses, root-switch invalidation with reused RID values,
frontend cache rebuild with a different pack-id assignment, shadow metadata
rebinding, and active-index cleanup on destruction. Log:
`assets/validation/resource-cache/after.txt`. Existing map_props (Test Track
and ROC placements), night_props (window/sign data), ui_lifetime and save_io
suites pass. These checks do not measure full city load-time improvement.
SLRR_rev `SLRR_rev:docs/formats/rpk.md` and `SLRR_rev:src/formats/rpk.ts` were
consulted for RPAK structure and text/binary payload distinction; no parser
implementation was copied.

PR #145 was validated and merged at the user's request; #127/#101/#77 are
closed. For this resource wave, in-game menu/garage/city/track loading still
requires user confirmation before merge. No production Java is modified.

## Issues #80 / #95: RPAK ranges and bounded ground-node traversal

`src/resources/rpk_index.cpp:RpkIndex::parse_rpak` reads only the header,
dependencies and TOC, leaving payloads on disk until first use. It checks file
sizing, 64-bit dependency-count sums, dependency/table spans, record count versus
minimum TOC record size, alias/bounds spans, and 64-bit offset+size against
the file snapshot before publishing entries. It parses into a temporary
pack: a bad record rejects the TOC instead of leaving a usable prefix.
File loading and allocations are inside an exception boundary. An open
pack with a rejected TOC retains its assigned id/path but has no entries.

`RpkPack::file_size` records the validated snapshot. Uncached read_payload
checks both that snapshot and the current stream length before allocating
the payload, and contains allocation/read exceptions for preload callers.
Descriptor cache hits remain immutable snapshots as described in #107;
this does not add hot pack editing. A file truncated after TOC parsing is
rejected by an uncached payload read before allocation.

`src/resources/scene_instances.cpp:walk_ground_node` visits each in-range
file offset once per GroundWalk. Cycles and repeated child pointers no
longer cause exponential recursion or duplicate placements/geometry. The
existing depth and byte-range guards remain; chunk iteration uses remaining
byte counts. Repeated node data is consumed once in first traversal order,
not interpreted as a new placement on each graph edge.

Validation: Release host compiles. rpk_validation covers huge TOC counts,
dependency addition overflow, huge payload sizes, offset+size overflow,
truncated aliases/bounds, oversized table ranges, a file truncated after
indexing, a two-edge self-cycle, and two children sharing a placement node.
All 80 actual RPK files / 11367 TOC entries are accepted. Actual Test Track
and ROC placement counts remain 1413 and 1791 respectively, matching the
previous wave's logs. Existing resource_cache suite passes. Evidence is in
`assets/validation/rpk-map-validation/`. No unsafe baseline cyclic walk or
huge reserve is deliberately executed. No game Java/data is modified.
SLRR_rev `SLRR_rev:docs/formats/rpk.md` and `SLRR_rev:src/formats/rpk.ts` were
consulted for RPAK spans and record contracts; no external code copied.

PR #147 was validated and merged at the user's request; #88/#89/#74 are
closed. In-game loading of garage, city and tracks remains the validation
step before merging this resource-validation wave.

## Issues #108 / #97: audio admission, PCM reuse and playlist recovery

`src/platform/host_sfx.cpp` admits requests before WAV reads/source creation.
At most 24 of 32 voices may be loops, leaving capacity for one-shots. At full
capacity an existing one-shot is selected for replacement before decoding,
but retired only when the replacement buffer is ready. Existing menu/burst
coalescing is retained. Rejected loop requests increment diagnostics without
reading their WAV. This is a common loop budget, not new engine-vs-ambient
priority; a 25th loop can still be denied until another loop stops.

Predecoded SDL3_mixer `MIX_Audio` samples are shared between tracks and held
in a 16 MiB decoded-PCM / 64-entry LRU cache (decoded size counted as 32-bit
float frames). Each track selects loop (`MIX_PROP_PLAY_LOOPS_NUMBER` -1) or
one-shot playback independently. Playing tracks hold their own reference to
the sample, so it survives cache eviction; root reset stops voices and clears
cached data/counters. `ResourceRef.cache`/`precache` on a sound decode it
ahead of play and pin it (`host_sfx_precache`, #748): pinned samples are never
evicted, pins take at most 8 MiB (half the cache), and `ResourceRef.unload`
releases the pin (`host_sfx_release`). `host_audio` owns one SDL3_mixer mixer per group
(effects, music, FMV) with independent gains; SDL mixes on its own thread.
Sounds above the cache limit can play up to the 64 MiB per-effect bound,
checked while decoding (32-bit float frames at the mixer rate). `wave_reads`
counts uncached load attempts, not OS file reads.

Muffled low-rate effects (#389): after #386 the stock 11/22 kHz samples
(cash register `frontend/sounds/money.wav`, U8 11025 Hz mono) sounded
"underwater". FMOD's software mixer upsampled with linear interpolation, which
keeps the spectral images above the source Nyquist frequency; SDL's
band-limited resampler removes them (offline 48 kHz renders of `money.wav`:
8-16 kHz at -65/-70 dB with FMOD, -115/-124 dB with SDL). `host_audio_load_pcm`
now decodes effects and stock Cinepak PCM once, upsamples them linearly to the
mixer rate (effects wrap at the loop boundary, as FMOD's looping samples did)
and loads raw float PCM; pitch changes resample from the mixer rate. Mono is
scaled by 1/sqrt(2), FMOD's centred-pan level: SDL copies mono to both front
speakers at full gain, +3 dB over FMOD. WAV `smpl` loop points are ignored
(`MIX_PROP_AUDIO_LOAD_IGNORE_LOOPS_BOOLEAN`): SDL_mixer reported an infinite
duration for `sound/wav/surface/Slip.wav`, so the surface slip effect never
loaded. The 7.1 default device is not involved: SDL fills only FL/FR for mono
and stereo sources. Validation: `money.wav`, `mnuselect.wav`,
`Dialog_Message.wav`, `Elevator_Beep.wav`, `N2O_trigger.wav`, `engine/up.wav`
and `Slip.wav` played through `host_sfx` and captured from the effects mixer
match FMOD 2.04 offline renders band for band (0-22 kHz) and in peak/energy;
`audio_recovery` and `video_safety` pass.

Spatial audio (#390): world sounds were all centred. `SfxRef.nplay` ignored
the position scripts pass (garage jack, City applause, shock absorbers), the
player's car was never placed and only traffic had a hand-made pan. SLRR_rev
4ca11c2 (its audio `vehicle-audio.ts` and `traffic-audio.ts`) uses Web Audio
`PannerNode`s with the inverse distance model (`mindist`/`maxdist`, rolloff
.25 for vehicles) and an HRTF pan, without Doppler or reverb. The host now has
placed voices in `host_sfx` (constant-power pan, the same distance model,
Doppler from the source velocity and the camera's smoothed velocity, c =
343 m/s, factor clamped to 0.5-2 and smoothed per frame; a camera jump over
25 m or 120 m/s is a cut, not motion) and a world group on the effects mixer.
`audio_reverb.cpp` is a Freeverb network (Jezar's public-domain tunings) plus
a damped feedback delay; the group callback captures the dry world signal and
the mixer post-mix callback adds the wet signal, so the tail survives the end
of the tracks (SDL_mixer skips an idle group). Presets by section: garage
(room .62, wet .20, 38 ms echo), city (room .38, wet .12, 115 ms slapback),
open track (wet .05, 260 ms echo); menus dry. Placed now: SfxRef sounds with a
position, the player's and AI engines/exhaust/nitro (reference 6 m, so the
cockpit and chase views stay centred), slide loop, skid chirp, impacts,
traffic engines and radios, map ambience emitters (traffic and ambience keep
their own gain laws). Validation: `audio_recovery` checks gain .2 at 10 m
(reference 2, rolloff 1), full right pan, silence past the maximum, the
Doppler ratio 343/313 for a source closing at 30 m/s on the track frequency
ratio, the three option switches, and an impulse through each preset (rings
and decays; None dry). In game (ValoCity bench drive, temporary probe) the
city preset engaged and the wet signal sat about 10 dB under the world
group; the Options SOUND page toggles save `audio_*` lines (screenshots in
`assets/validation/issue390-spatial-audio/`). Not checked by ear. Loop pitch
and gain updates now reject non-finite inputs via the same finite defaults
as play_file. HostSfxStats exposes rejection/read/hit/cache diagnostics.

Exit crash (#396): since #390 every run that quits cleanly, and so every
bench drive, ended in a segfault (exit 139). With stdout redirected the log
looked cut mid-drive (`[bench] t=5.5`) because the buffered `[bench] drive
done` line was lost. Under cdb the main thread was in `exit()` running
static destructors while SDL's audio thread (`SDLAudioP*`) faulted in
`EnvironmentReverb::process` on a comb buffer with a null data pointer. The
mixers belong to `HostAudio`, whose last holders are statics in `host_sfx`
and `host_music`, so the post-mix callbacks keep running during static
destruction. `world_reverb()` was a function-local static built after those
holders and therefore destroyed before them (as was `world_input`). Fix: both
are heap objects that are never freed, so the audio thread can call the
callbacks until the process ends. Validation: the ValoCity bench drive above
reaches `[bench] drive done` and `[boot] game exit=0` and exits 0.

`src/platform/host_music.cpp` tries at most one playlist pass when opening
a track fails, preserving next/previous direction. A stream failure advances
through the same bounded recovery path. A wholly unreadable set remains
stopped; update does not continuously retry it. Explicit change/next can
retry later. HostMusicStats exposes attempts/failures/current track for
diagnostics. No Java native or music-set/mode contract is added.

Pre-FMOD validation: Release host compiles. audio_recovery creates only digital-silence
PCM WAVs in an isolated fixture and mutes playback. Actual XAudio2/Media
Foundation checks pass: 24 loops share one disk read; the next loop is
rejected before I/O; nine distinct one-shots are admitted with 32 total
voices while existing loops remain; NaN loop updates do not interrupt the
voice; 65 new cues exercise the 64-entry limit while an evicted playing
buffer stays valid. Root reset releases voices/cache. An unreadable music
file is skipped to a valid WAV in both directions; an all-broken two-track
set makes two attempts then stays stopped through 100 updates. Mid-stream
fill-error recovery is implemented but not fault-injected by this fixture.
Log: `assets/validation/audio-recovery/after.txt`. resource_cache regression
also passes. These silent tests do not validate perceived sound balance or
engine/ambient priorities in gameplay; listen in menus, garage and city
before merging. SLRR_rev `SLRR_rev:docs/music.md` consulted for set contracts;
no external implementation copied. No production Java/game assets modified.

PR #148 was validated and merged at the user's request; #80/#95 are closed.

## Video frame bounds and shutdown (#78, #102)

The DirectShow Sample Grabber accepts only a complete VIDEOINFOHEADER describing
packed RGB32 (one plane, BI_RGB). Width/height validation rejects zero, negative
width, INT32_MIN height and byte counts beyond the signed 32-bit sample API.
`video_rgb32_bytes` and `video_copy_rgb32` in `include/slrr/video_frame.hpp`
validate the actual returned sample span before copying. The second
GetCurrentBuffer result, not scratch capacity or the initial query, determines
the valid bytes. Short samples never publish a new frame or copy stale rows.
Negative-height images retain top-down order; positive heights are flipped.
Dynamic media-format renegotiation is not implemented by this change.

WM_CLOSE only requests quit in the libbgfx backend. The main loop returns early
when quit is already requested and skips presentation if quit is requested
mid-frame. Backend close destroys/resets its FMV texture, dimensions and serial
before bgfx shutdown; HWND destruction remains after shutdown (this order was
already correct before this fix). Repeated close was verified.

Validation: Release build and `video_safety` pass. Synthetic pixel fixtures
cover both orientations, short/empty samples, extra trailing bytes and invalid
or overflowing dimensions. A real Direct3D 11 window test sends WM_CLOSE,
checks the HWND is still valid through mainloop_frame's quit return, then
checks it is destroyed by close and that close can be repeated. Test log:
`assets/validation/video-safety/after.txt`. Existing present/hiz shader-link
warnings (#105) were observed in that historical test; the backend still opened
and the test passed. The inactive passes and those programs are now removed;
this does not enable HiZ occlusion. Actual DirectShow decoder fallback, intro playback and FMV texture
allocation/release during playback remain manual validation; the synthetic
copy tests do not claim to cover a full decoder graph.


Intro cancellation follow-up (#102): `video_fmv_play_boot_intros` now takes a
boolean pump callback. False aborts the sequence, including ESC-release waits,
closes the active video and clears OSD blocking. Boot returns through renderer
cleanup before starting Init when the window was closed during intros. The
video_safety suite checks cancellation both before opening a decoder and after
opening a generated silent AVI; no later intro is opened. Immediate LibVLC
cancellation can log demux errors in this fixture; actual rendered frames are
not asserted. Release build and the suite pass.

Video without VLC (#216): 64-bit Windows ships no Cinepak codec (only the
32-bit `SysWOW64\iccvid.dll`), so without LibVLC both the AVIFile and the
DirectShow paths failed and every intro and `prime.avi` was skipped.
`video_fmv_open` now tries `src/platform/video_cinepak.cpp` first: it indexes
the AVI, decodes Cinepak frames in order into BGRA and plays PCM audio through
a track on the dedicated SDL3_mixer FMV mixer, whose position drives the
frame clock. EOF or an early track stop falls back to wall time from the last
valid position without jumping the picture. PCM is loaded as raw audio
(unsigned 8-bit or signed 16-bit, mono/stereo) and released before its shared
mixer owner. Looping replays the same track from its first sample. Files it rejects
(another codec, or a first frame it cannot decode) still go to LibVLC, then
AVIFile/DirectShow. The video_safety suite checks the decoder and a generated
Cinepak AVI with PCM audio.

## A tilted main body turns the parts mounted on it (#555)

Problem (Elias): on the MC GT, GT-B and GTLE, the front splitter showed as a
plate sticking out under the front bumper, most visibly in the catalog. In
the original game it is a valance tucked under the bumper.

Cause: the splitter and both front indicators hang on `F grill frame B`,
whose first `body` line is pitched -0.262 rad. After loading a part the
executable re-expresses its slots against its main body (0x0046E400; the
main body is the first `body` line, or the body before a `bone` line,
handlers 0x0046BB80 and 0x0046C280) and places children with them
(`install` -> 0x00474600 -> 0x00472E80). The host ignored body frames.

Measurements in a copy of the original 2.2.1 game:
- Captures with only that body changed (pitch 0, +-0.262, yaw 0.785,
  position +0.2 m, pitch -1.571) showed that only the body's rotation
  matters and that it turns the children, not the frame.
- Pose dumps: the three part classes got an `isStreetLegal` override (the
  garage calls it on the part under the cursor) that writes `getPos` and
  `getOri` of the part and the chassis to a file; the executable compiles the
  `.java` itself. At body pitches 0, -0.262 and -0.524, both children's
  orientation changes by exactly twice the pitch, and their positions fit a
  rotation by twice the pitch about one fixed point within 6 mm. `getPos`
  of the frame is not its origin: placed by its children's untilted poses,
  that point falls within 1.5 cm of the main body's centre (body position
  plus its shape's centre, without the body's own rotation).

Fix: `mount_matrix` (`src/resources/part_runtime.cpp`) turns a parent's slot
by twice its main body's rotation about that body's centre, cached in
`PartConfig::mount_turn`. Every place that puts a child on a parent's slot
uses it. Earlier versions (the rotation once, about the origin or the centre;
twice about the fitted point taken from the frame's `getPos`) left the
splitter too low, then too far back; Elias confirmed this one in game.

Scope: of all game CFGs, only the MC's grill frame B has a tilted main body
and slots for other parts (the MC/Prime hoods, the mirrors and the Focer
taillights tilt their main body but carry nothing).

Limitations: the rule is fitted on one part and pitch only (yaw checked by
eye); the frame's own `getPos` also moves about 4 cm with the body's pitch,
which the host does not reproduce (not visible in game).

## GameRef removal without registry scans (#621)

`gameref_remove` runs once per finalized `RenderRef`/`Part`/`GameRef`, about a
thousand times per collection in career. It no longer scans `g_refs`: aliases
come from `g_aliases` (written by `gameref_bind_alias`, stale entries checked on
use) and orphaned children from the node's `children` list, which
`gameref_set_parent` keeps in step with `parent`. `character_forget` likewise
uses `g_link_children` and `g_animations`. Collection pauses fell from up to
348 ms to 11-17 ms; see [scripting/vm-gc.md](../scripting/vm-gc.md#collection-pauses-621).
