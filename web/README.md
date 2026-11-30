# OpenSLRR site

The presentation page of https://eliasfd3s.github.io/openslrr/, in React (Vite).

- `npm install`, then `npm run dev` to work on it, `npm run build` to publish.
- The build writes `index.html`, `launcher/index.html`, `site/`, `img/`,
  `shots/` and the launcher assets in `launcher/` to the root of the `pages`
  branch, which GitHub Pages serves. It never empties that folder (the
  `prebuild` script only clears `site/`). Keep both generated HTML files and
  `site/` in sync when publishing; the launcher page is served at
  `/openslrr/launcher/`.
- `docs/` at the branch root holds the documentation site (a separate,
  prebuilt app with hash routes such as `docs/#/build`). The home page links
  to it.
- Screenshots in `public/shots/` are OpenSLRR captures at 2560×1440 using the
  game data of SLRR 2.2.1 MWM.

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
