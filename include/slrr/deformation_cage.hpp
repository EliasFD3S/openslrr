#pragma once

#include "slrr/ror_soft_body.hpp"
#include "slrr/vehicle_dynamics.hpp"
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace slrr::physics {

// Attached volume cage, adapted from the SLRR_rev XPBD panel solver.
class DeformationCage {
public:
  // The node grid follows the box (#576): about one node every 0.3 m for a
  // chassis, 0.2 m for a panel, two layers across a thin side; `grid`
  // forces one (a restored cage).
  DeformationCage(Vec3 minimum, Vec3 maximum, double mass, std::array<int, 3> grid = {});
  DeformationCage(Vec3 minimum, Vec3 maximum, double mass, Vec3 mount, bool hood,
                  std::array<int, 3> grid = {});
  void impact(Vec3 point, Vec3 normal, double speed, double radius);
  // A dent of a given depth at `point` along `normal` (#576: the depth the
  // crash load path gives), fading over `radius`, held plastic at once.
  void crush(Vec3 point, Vec3 normal, double depth, double radius);
  // A wide face pushed in flat (a wall, another car): every node within
  // `depth` of the face the push meets first goes back to that depth,
  // fully within `width` of the push's line and fading over as much again
  // beyond it; the face buckles a little, not as a perfect plane.
  void crush_flat(Vec3 point, Vec3 normal, double depth, double width);
  // Hard parts inside the cage (#576: the engine, the seats, the wheels), as
  // boxes in the cage's frame: no node goes into one, so a dent stops at it.
  void set_obstacles(std::vector<std::pair<Vec3, Vec3>> boxes);
  using GroundContact = std::function<bool(Vec3 position, Vec3& point, Vec3& normal)>;
  // Advances by `steps` vehicle solver steps. The cage keeps its own fixed
  // rate (kRate, the former solver rate) whatever the solver runs at (#380):
  // its compliance, mount strength and settling were tuned for that step.
  // Returns whether a cage step ran.
  bool advance(unsigned steps, const GroundContact& ground = {});
  static constexpr unsigned kRate = 120;
  // The solver (#580): Rigs of Rods beams (RorSoftBody::advance_ror, as
  // SLRR_rev's panels) by default; SLRR_CAGE_XPBD=1 keeps the former XPBD
  // projection.
  static bool use_ror();
  Vec3 displacement(Vec3 point) const;
  // The box round the nodes where they are now, in the cage's frame (#654:
  // the floor patch a step's ground queries read).
  void node_bounds(Vec3& lo, Vec3& hi) const;
  Matrix carry_frame(const Matrix& original) const;
  bool active() const { return active_; }
  bool released() const { return released_; }
  float condition() const;
  // The cage's shape as text (#576, saved with the car): how it was built and
  // where each node now is. restore builds it again, holding that shape as
  // its plastic rest, settled; null when the text is not a cage.
  std::string serialize() const;
  static std::unique_ptr<DeformationCage> restore(const std::string& text);

private:
  struct Node {
    Vec3 rest, position, velocity, previous, lambda;
    bool fixed = false;
    Vec3 floor_point, floor_normal;
    int mount = -1;  // which mount group holds it (RoR mounts, at most 4)
  };
  // scale: 1, or 0.3 for a bending beam two nodes apart (SLRR_rev).
  struct Beam { int a, b; double original, rest, compliance, lambda = 0, scale = 1; };
  Vec3 minimum_, extent_;
  int nx_ = 5, ny_ = 2, nz_ = 7;
  int index(int x, int y, int z) const { return (z * ny_ + y) * nx_ + x; }
  void build(std::array<int, 3> grid, double spacing);
  // SLRR_rev's beam stiffness `k` (N/m, a scale-1 beam) for its own grid of
  // `reference` = (nx - 1)(nz - 1) cells (#585), carried to this grid.
  void set_stiffness(double k, double reference);
  // SLRR_rev's mount layout: each target's nearest free node on the bottom
  // and on the top layer, one mount group per target.
  void anchor_layers(const std::vector<Vec3>& targets);
  // Construction, for serialize: the panel form takes a mount and hood flag.
  double mass_ = 0;
  Vec3 mount_;
  bool panel_ = false, hood_ = false;
  double inverse_mass_;
  double yield_ = .003, plastic_rate_ = 120;
  double mount_strength_ = 0, impact_load_ = 0;
  unsigned age_ = 0, quiet_ = 0;  // cage steps
  double clock_ = 0;  // solver time not yet stepped, seconds
  bool active_ = false, released_ = false;
  std::vector<Node> nodes_;
  std::vector<Beam> beams_;
  std::array<int, 2> hood_stops_{-1, -1};
  std::vector<std::pair<Vec3, Vec3>> obstacles_;
  void keep_out_of_obstacles();
  void yield_beams();
  double step(const GroundContact& ground);
  double step_ror(const GroundContact& ground);
  RorSoftBody ror_;
  bool ror_ready_ = false;
  void ror_configure();
};

}  // namespace slrr::physics
