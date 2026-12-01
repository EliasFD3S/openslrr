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
