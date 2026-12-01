// SPDX-License-Identifier: GPL-3.0-only
// Structured crash damage (#576): a car as members along its load paths.
//
// A hit's energy reaches the struck member first (a fender, a bumper), which
// crushes up to its capacity and passes the rest to the members behind it
// along the push: a rail, then the engine or a wheel, then the cabin. Hard
// members (the engine, the seats, the wheels) do not crush: the dent stops
// at their face, and the energy that reaches them is theirs (the engine
// leaves its mounts, a wheel's arms bend). So a small hit dents the fender
// alone and a big one goes through to the cabin, instead of a car crushed
// like a pancake. OpenSLRR model: average crush forces of road car
// structures, not values recovered from the game.
#pragma once

#include "slrr/vehicle_dynamics.hpp"

#include <string>
#include <vector>

namespace slrr::physics {

struct CrashMember {
  enum class Kind { Panel, Rail, Cabin, Hard };
  Kind kind = Kind::Panel;
  // The member's box in the chassis frame (metres).
  Vec3 minimum, maximum;
  // Average crush force (N) and how far it crushes at most (m). A hard
  // member's travel is how far it is pushed back on its mounts before it
  // stops the dent (an engine, a wheel; a seat 0); its force, when it has
  // one, pushes it on by up to 1.3 times that travel with the energy left.
  double force = 0, travel = 0;
  // How far it has crushed so far (m): a dented member has less left.
  double crushed = 0;
  // Who it is, for the host: an index into its own list (a part, a wheel).
  int owner = -1;
  std::string name;
};

// What one hit did, member by member.
struct CrashResult {
  // Depth of the crush at the hit, along the push (m), and the energy it
  // took (J); the energy left over went into the cabin.
  double depth = 0, absorbed = 0, cabin = 0;
  struct Share {
    size_t member = 0;
    double energy = 0;  // J it took (a hard member: J that reached it)
    double crush = 0;   // m it crushed (0 for a hard member)
    double entry = 0;   // distance from the hit to its face along the push (m)
  };
  std::vector<Share> shares;
};

// The members a push from `point` along `direction` (into the car, in the
// chassis frame) meets within `radius` of its line, nearest first, and the
// energy each takes. A deformable member crushes by energy / force up to
// what it has left; the dent cannot pass a hard member's face, so the
// members behind a hard one take its remaining energy without adding to the
// depth; the cabin takes what is left. Members are updated (crushed).
// `gap_force` (N, #583) resists the space between members (the body's
// unlisted structure); 0 lets it crush for free.
CrashResult crash_load_path(std::vector<CrashMember> &members, Vec3 point, Vec3 direction,
                            double energy, double radius = .3, double gap_force = 0);

// Typical average crush forces and travels (OpenSLRR choices, a 1.2 t car;
// the host scales by the car's mass).
inline constexpr double kBumperForce = 60e3, kBumperTravel = .10;
inline constexpr double kPanelForce = 25e3, kPanelTravel = .25;
inline constexpr double kRailForce = 300e3, kRailTravel = .55;
inline constexpr double kSideForce = 180e3, kSideTravel = .25;
inline constexpr double kCabinForce = 1.2e6;
inline constexpr double kRoofForce = 70e3, kRoofTravel = .3;
inline constexpr double kGapForce = 150e3;

}  // namespace slrr::physics
