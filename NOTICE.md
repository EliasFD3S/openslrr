# Notices

OpenSLRR is distributed under the GNU General Public License, version 3 only
(GPL-3.0-only); see [LICENSE](LICENSE).

## Code written before the relicensing (#571)

Until December 2026 OpenSLRR was released under the MIT License. That code is
Copyright (c) 2026 EliasFD3S and OpenSLRR contributors; its MIT notice is kept
in [LICENSES/MIT-before-GPL.txt](LICENSES/MIT-before-GPL.txt), as the MIT
License requires. The project as a whole, including that code, is now
distributed under GPL-3.0-only.

## Third-party code

- **Boost.Context** supplies the cooperative script stacks on Linux and
  macOS. See [Boost Software License 1.0](LICENSES/Boost-1.0.txt).

- **SLRR_rev soft-body solver** — `src/physics/ror_soft_body.cpp` and
  `include/slrr/ror_soft_body.hpp` are adapted from SLRR_rev
  (https://github.com/nedobylskiy/SLRR_rev) `native/soft-body/solver.cpp` at
  revision `33fc65e099bfe96e2d51c94674ef82255403cca9`.
- **Rigs of Rods** — the beam force, plastic-yield and semi-implicit node
  integration in `RorSoftBody::advance_ror` are adapted (through SLRR_rev) from
  Rigs of Rods `ActorForcesEuler.cpp` at revision
  `ebf31a2187bbc31a38331a86b233dfa7e60c52fb`. Copyright 2005-2012 Pierre-Michel
  Ricordel, 2007-2012 Thomas Fischer, and the Rigs of Rods contributors.
  GPL-3.0-only.

## Street Legal Racing: Redline game data

Street Legal Racing: Redline and its game data (scripts, models, textures,
sounds, music and video) are the property of their rights holders and are
**not** covered by this project's GPL-3.0-only license. This repository does
not contain that data.

On 5 December 2026, ImageCode (RAXAT), the developer of SLRR, gave the
OpenSLRR maintainer permission to share the **SLRR 2.2.1 MWM** game files for
use with OpenSLRR. This permission:

- covers only the 2.2.1 MWM release, not SLRR 2.3.1 or the Steam release;
- applies to distributions that ship those files separately from this
  repository (for example through the OpenSLRR launcher), not to this source
  tree;
- grants no license over that data to anyone else: it stays under its rights
  holders' terms and may not be redistributed under GPL-3.0.

The distribution that ships these files is deliberately incompatible with
SLRR 2.3.1, so it cannot be used to bypass the copy protection of the
commercial release.
