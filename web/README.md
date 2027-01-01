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
- Screenshots in `public/shots/` are OpenSLRR captures at 2560×1440 using the
  game data of SLRR 2.2.1 MWM.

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

The launcher page (`launcher/index.html`, `src/launcher.jsx`,
`src/launcher.css`) uses the OpenSLRR Launcher's “Circuit Blacked Out” design,
scoped to `html.circuit`; the engine home page keeps its own style. Its copy
follows the launcher README. The launcher repository is private, so the page
offers no launcher download.

Its assets are in `public/launcher/`, taken from the launcher repository
(`ui/assets/`, `docs/images/`) and served locally, with no remote font or CDN
requests:

- `fonts/`: Barlow Condensed Bold and ExtraBold Italic and Inter Variable,
  subset to Latin and converted to WOFF2 (see `fonts/README.txt`), with their
  SIL Open Font License files.
- `art/`: the launcher mark (`mark.svg`) and the fictional track diagram, both
  under the launcher's MIT licence (notice in `track-LICENSE.txt`).
- `shots/`: the four launcher captures (1120×720, sample data, not gameplay)
  as lossless WebP plus 560 px WebP for `srcset`, and a JPEG for `og:image`.
