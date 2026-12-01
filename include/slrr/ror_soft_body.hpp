// SPDX-License-Identifier: GPL-3.0-only
// Soft-body panel solver (#571), adapted from SLRR_rev
// (https://github.com/nedobylskiy/SLRR_rev) native/soft-body/solver.cpp at
// 33fc65e099bfe96e2d51c94674ef82255403cca9. advance_ror is adapted, through
// SLRR_rev, from Rigs of Rods ActorForcesEuler.cpp at
// ebf31a2187bbc31a38331a86b233dfa7e60c52fb: Copyright 2005-2012 Pierre-Michel
// Ricordel, 2007-2012 Thomas Fischer, and the Rigs of Rods contributors,
// GPL-3.0-only. See NOTICE.md.
//
// SLRR_rev runs it as a freestanding WebAssembly module with one global
// instance per panel; here each panel owns a RorSoftBody. The buffers keep
// SLRR_rev's layouts (xyz per node, six numbers per beam, a mount record of
// four numbers plus its node indices) so its cage builders and saved damage
// map onto it unchanged. The host's exp and box_contact imports are std::exp
// and the box_contact callback.
#pragma once

#include <array>
#include <functional>
#include <vector>

namespace slrr::physics {

class RorSoftBody {
 public:
  static constexpr int kMaxNodes = 512, kMaxBeams = 8192, kMaxMounts = 4, kMaxBoxes = 64;
  // Beam record: a, b, initial length, plastic rest length, lambda (XPBD) or
  // stress (RoR), stiffness.
  static constexpr int kBeamStride = 6;
  // Box record: min xyz, max xyz, restitution, friction.
  static constexpr int kBoxStride = 8;
  // Contact plane record per node (advance_ror): normal xyz, offset,
  // plane velocity xyz, kind (0 none, 1 static, 2 moving).
  static constexpr int kPlaneStride = 8;

  // n nodes, b beams, m mounts, total mass (kg) shared evenly. False, and
  // nothing changed, when out of range (SLRR_rev configure).
  bool configure(int nodes, int beams, int mounts, double mass);
  int nodes() const { return nodes_; }
  int beams() const { return beam_count_; }
  int mounts() const { return mount_count_; }
  int mount_stride() const { return mount_stride_; }

  // The buffers (SLRR_rev buffer ids 0-11), sized for the configured counts.
  std::vector<double> positions, rest, velocities, previous, anchor_lambda, incoming,
      anchor_velocity, ground, beam_data, mount_data, boxes, planes;
  int box_count = 0;
  bool set_colliders(int count);

  // A node met a box: its first coordinate index (node * 3), the axis, the
  // side (-1 the box's min face, 1 its max) and the box's restitution and
  // friction (SLRR_rev's box_contact import).
  std::function<void(int index, int axis, double side, double restitution, double friction)>
      box_contact;

  // XPBD path (SLRR_rev): predict, then iterations of solve, then
  // release_mounts and finish.
  void predict(double dt, double gravity, bool attached);
  void solve_constraints(double dt);
  void solve_contacts();
  void solve(double dt) {
    solve_constraints(dt);
    solve_contacts();
  }
  // True when a mount was overloaded for 2/240 s: every mount breaks.
  bool release_mounts(double dt, double strength);
  // Plastic creep and velocities; false on a non-finite position.
  bool finish(double dt, double yield_strain);

  // Rigs of Rods path: explicit beam forces with plastic yield and
  // semi-implicit node integration in sub-steps of at most 0.5 ms (bounded
  // by each node's stiffness and damping), mounts as stiff springs to their
  // rest targets, ground and contact planes. Returns the sub-steps taken, 0
  // on a rejected dt (above 0.1 s) or a non-finite result.
  int advance_ror(double dt, double gravity, bool attached, double yield_strain,
                  double mount_strength);

 private:
  int nodes_ = 0, beam_count_ = 0, mount_count_ = 0, mount_stride_ = 0;
  double inverse_mass_ = 0;
  std::vector<double> ror_forces_, ror_damping_, ror_mount_load_, ror_rest_, ror_ground_,
      ror_plane_offset_, ror_node_k_, ror_node_d_;
};

}  // namespace slrr::physics
