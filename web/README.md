# OpenSLRR site

The [OpenSLRR site](https://eliasfd3s.github.io/openslrr/) uses React and Vite.

- Run `npm ci` and `npm run dev` from `web/` for development.
- Run `npm run build` and commit the generated files alongside their sources.
  GitHub Pages serves the root of the `pages` branch. Vite writes the home,
  `graphics/` and `launcher/` entry points, bundles in `site/` and files from
  `public/`. Only `site/` is cleared on a rebuild. Remove obsolete public files
  from both locations when replacing them.
- `docs/` at the branch root holds the documentation site (a separate,
  prebuilt app with hash routes such as `docs/#/build`). The home page links
  to it.
- Home page screenshots are 1920×1080 frames from the OpenSLRR trailer.
  The MP4 and English WebVTT captions live in `public/media/`. Keep the
  player click-to-play with `preload="none"` and the poster in `public/shots/`.
  The footage includes the demo race and staged physics tests with edited
  timing, voiceover and sound effects.

## Graphics comparison

[Graphics](https://eliasfd3s.github.io/openslrr/graphics/) uses the engine
page layout. `src/graphics.jsx` lists the scenes. Each has a stable link
such as `graphics/?scene=lamps`. Use `graphics/#performance` for frame times.

For each scene in `public/graphics/shots/`, keep the `-before.webp` and
`-after.webp` captures as lossless 1920×1080 pairs. Also supply `-before-960.webp`,
`-after-960.webp` for narrow displays and one 192×108 `-thumb.webp`.
The viewer loads the selected pair and the thumbnails. The expanded view
always uses the full-size pair.

`src/components/DriveResults.jsx` uses `src/drive.json` from the daylight
replay in [PR #797](https://github.com/EliasFD3S/openslrr/pull/797). Each build
has one run. Each `frameMsPerSecond` value averages 60 consecutive frame
times in milliseconds. The `whole` and `warm` statistics and the `met` counts
use individual frame times. The warm interval starts after the first 900
frames. The gallery captures came from separate runs at several stages of
the lighting changes.

## Launcher page

The launcher uses the same navigation, fonts, buttons, panels and colour
variables as the engine home page. Keep its DX11 entry distinct from the
public engine’s Vulkan and Metal builds. The launcher is private. Direct
visitors to the public engine setup instructions instead of a private installer.

The four screenshots in `public/launcher/shots/` show sample data. Each
has a 1120×720 version and a 560 px preview. The gallery links to the
full-size images. Preserve the licence notices with the original artwork
and fonts under `public/launcher/`.
