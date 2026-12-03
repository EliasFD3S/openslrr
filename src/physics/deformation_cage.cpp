#include "slrr/deformation_cage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <utility>

namespace slrr::physics {
namespace {
// Nodes along an extent at about `spacing`, between 2 and `most`.
int nodes_along(double extent, double spacing, int most) {
  return std::clamp(static_cast<int>(std::lround(extent / spacing)) + 1, 2, most);
}
}  // namespace

DeformationCage::DeformationCage(Vec3 minimum, Vec3 maximum, double mass, std::array<int, 3> grid)
    : minimum_(minimum), extent_(maximum - minimum) {
  mass_ = mass;
  build(grid, .3);
  inverse_mass_ = static_cast<double>(nodes_.size()) / std::max(15.0, mass);
  // SLRR_rev's chassis (vehicle-3d.ts register, root): 1.08 MN beams on a
  // 5 x 7 grid, yield strain 0.016, and its "central-four" mounts at the
  // centre +/- 0.32 of the width and +/- 0.12 of the length.
  set_stiffness(1.08e6, 4.0 * 6.0);
  yield_ = .016;
  const Vec3 centre = minimum_ + extent_ * .5;
  anchor_layers({centre + Vec3{-.32 * extent_.x, 0, -.12 * extent_.z}, centre + Vec3{.32 * extent_.x, 0, -.12 * extent_.z},
                 centre + Vec3{-.32 * extent_.x, 0, .12 * extent_.z}, centre + Vec3{.32 * extent_.x, 0, .12 * extent_.z}});
}

void DeformationCage::set_stiffness(double k, double reference) {
  // A finer grid puts more beams side by side than end to end: soften each
  // so the cage is as stiff as SLRR_rev's coarser one.
  const double finer = std::sqrt((nx_ - 1) * (nz_ - 1) / std::max(1.0, reference)) * (ny_ - 1);
  for (auto& beam : beams_) beam.compliance = finer / (k * beam.scale);
}

void DeformationCage::anchor_layers(const std::vector<Vec3>& targets) {
  for (auto& node : nodes_) {
    node.fixed = false;
    node.mount = -1;
  }
  int group = 0;
  for (const auto& target : targets) {
    for (int y : {0, ny_ - 1}) {
      int nearest = -1;
      double distance = std::numeric_limits<double>::infinity();
      for (int z = 0; z < nz_; ++z)
        for (int x = 0; x < nx_; ++x) {
          const int i = index(x, y, z);
          const Vec3 offset{nodes_[i].rest.x - target.x, 0, nodes_[i].rest.z - target.z};
          const double squared = offset.dot(offset);
          if (!nodes_[i].fixed && squared < distance) {
            nearest = i;
            distance = squared;
          }
        }
      if (nearest >= 0) {
        nodes_[nearest].fixed = true;
        nodes_[nearest].mount = group;
      }
    }
    ++group;
  }
}

void DeformationCage::build(std::array<int, 3> grid, double spacing) {
  extent_.x = std::max(.02, extent_.x);
  extent_.y = std::max(.02, extent_.y);
  extent_.z = std::max(.02, extent_.z);
  nx_ = grid[0] >= 2 ? grid[0] : nodes_along(extent_.x, spacing, 9);
  ny_ = grid[1] >= 2 ? grid[1] : nodes_along(extent_.y, spacing * 1.5, 4);
  nz_ = grid[2] >= 2 ? grid[2] : nodes_along(extent_.z, spacing, 15);
  nodes_.clear();
  beams_.clear();
  for (int z = 0; z < nz_; ++z)
    for (int y = 0; y < ny_; ++y)
      for (int x = 0; x < nx_; ++x) {
        const Vec3 point = minimum_ + Vec3{extent_.x * x / (nx_ - 1),
                                         extent_.y * y / (ny_ - 1),
                                         extent_.z * z / (nz_ - 1)};
        nodes_.push_back({point, point, {}, {}, {}, false, {}, {}});
      }
  // A finer grid puts more beams side by side than end to end: soften each
  // so the cage stays as stiff as the 5 x 2 x 7 one it was tuned on.
  const double finer = std::sqrt((nx_ - 1) * (nz_ - 1) / 24.0) * (ny_ - 1);
  const int nx = nx_, ny = ny_, nz = nz_;
  for (int z = 0; z < nz; ++z)
    for (int y = 0; y < ny; ++y)
      for (int x = 0; x < nx; ++x) {
        const int a = index(x, y, z);
        for (int dz = 0; dz <= 1; ++dz)
          for (int dy = dz ? -1 : 0; dy <= 1; ++dy)
            for (int dx = (dz || dy) ? -1 : 1; dx <= 1; ++dx) {
              if (x + dx < 0 || x + dx >= nx || y + dy < 0 ||
                  y + dy >= ny || z + dz >= nz) continue;
              const int b = index(x + dx, y + dy, z + dz);
              const double length = (nodes_[a].rest - nodes_[b].rest).length();
              beams_.push_back({a, b, length, length, finer / 900000, 0, 1});
            }
        // The longer flex beams in the upstream cage have 30% stiffness.
        for (const auto& [dx, dz] : {std::pair{2, 0}, std::pair{0, 2}}) {
          if (x + dx >= nx || z + dz >= nz) continue;
          const int b = index(x + dx, y, z + dz);
          const double length = (nodes_[a].rest - nodes_[b].rest).length();
          beams_.push_back({a, b, length, length, finer / (900000 * .3), 0, .3});
        }
      }
}

DeformationCage::DeformationCage(Vec3 minimum, Vec3 maximum, double mass,
                                 Vec3 mount, bool hood, std::array<int, 3> grid)
    : minimum_(minimum), extent_(maximum - minimum) {
  mass_ = mass;
  build(grid, .2);
  const int nx = nx_, ny = ny_, nz = nz_;
  mount_ = mount;
  panel_ = true;
  hood_ = hood;
  // SLRR_rev's panels (vehicle-3d.ts register, Vehicle3D's hood): beams of
  // 240 kN times min(1, m / 15 kg) on a 3 x 3 grid (the hood 117 kN on its
  // 5 x 7), yield strain 0.04, mounts of max(12 kN, 2000 m) x 1.6 x 1.1 (the
  // hood 225 kN x 1.1).
  yield_ = .04;
  plastic_rate_ = hood ? 1 : 120;
  mount_strength_ = hood ? 225000 * 1.1 : std::max(12000.0, mass * 2000) * 1.6 * 1.1;
  inverse_mass_ = static_cast<double>(nodes_.size()) / std::max(2.0, mass);
  set_stiffness(hood ? 117e3 : 240e3 * std::min(1.0, mass / 15), hood ? 4.0 * 6.0 : 2.0 * 2.0);
  for (auto& node : nodes_) {
    node.fixed = false;
    node.mount = -1;
  }
  int group = 0;
  auto anchor = [&](Vec3 target) {
    for (int y = 0; y < ny; ++y) {
      int nearest = -1;
      double distance = std::numeric_limits<double>::infinity();
      for (int z = 0; z < nz; ++z)
        for (int x = 0; x < nx; ++x) {
          const int i = index(x, y, z);
          const Vec3 offset = nodes_[i].rest - target;
          const double squared = offset.dot(offset);
          if (!nodes_[i].fixed && squared < distance) {
            nearest = i;
            distance = squared;
          }
        }
      if (nearest >= 0) {
        nodes_[nearest].fixed = true;
        nodes_[nearest].mount = group;
      }
    }
    ++group;
  };
  for (double side : {-1., 1.})
    anchor(mount + Vec3{extent_.x * .32 * side, 0, 0});
  const int front = mount.z - minimum_.z > extent_.z * .5 ? 0 : nz - 1;
  anchor({minimum_.x + extent_.x * .5, mount.y, front == 0 ? minimum_.z : maximum.z});
  if (hood) hood_stops_ = {index(0, 0, front), index(nx - 1, 0, front)};
}

void DeformationCage::impact(Vec3 point, Vec3 normal, double speed, double radius) {
  if (speed < 2.0) return;
  const double excess = speed - 2;
  const double velocity = std::min(16.0, excess * .65);
  const double crush = std::min(radius * .45, excess * excess * .0018);
  if (mount_strength_ > 0) {
    const double mass = static_cast<double>(nodes_.size()) / inverse_mass_;
    // The chassis sweep resolves the wall before XPBD sees the contact.
    // Transfer its short load pulse over the estimated mount travel.
    constexpr double mount_travel = .045;
    impact_load_ = std::max(impact_load_, mass * speed * speed / (2 * mount_travel));
  }
  for (auto& node : nodes_) {
    if (node.fixed) continue;
    const double distance = (node.position - point).length() / radius;
    if (distance >= 1) continue;
    const double weight = (1 - distance * distance) * (1 - distance * distance);
    node.position += normal * (crush * weight);
    node.velocity += normal * (velocity * weight);
  }
  // The chassis sweep resolves world contact before the local XPBD step.
  // Apply its local crush before the constraints can spring back.
  yield_beams();
  active_ = true;
  age_ = quiet_ = 0;
}

void DeformationCage::crush(Vec3 point, Vec3 normal, double depth, double radius) {
  if (!(depth > .002) || !(radius > 0) || normal.length() < 1e-9) return;
  normal = normal.normalized();
  // A little of the crush is left as velocity, so the panel rings and
  // settles instead of snapping into its new shape.
  const double velocity = std::min(8.0, depth * 12);
  for (auto& node : nodes_) {
    if (node.fixed) continue;
    const double distance = (node.position - point).length() / radius;
    if (distance >= 1) continue;
    const double weight = (1 - distance * distance) * (1 - distance * distance);
    node.position += normal * (depth * weight);
    node.velocity += normal * (velocity * weight);
  }
  keep_out_of_obstacles();
  yield_beams();
  active_ = true;
  age_ = quiet_ = 0;
}

void DeformationCage::crush_flat(Vec3 point, Vec3 normal, double depth, double width) {
  if (!(depth > .002) || !(width > 0) || normal.length() < 1e-9) return;
  normal = normal.normalized();
  // The face the push meets first: the nearest node along it.
  double face = std::numeric_limits<double>::infinity();
  for (const auto& node : nodes_) face = std::min(face, (node.rest - point).dot(normal));
  const double velocity = std::min(8.0, depth * 12);
  for (auto& node : nodes_) {
    if (node.fixed) continue;
    const Vec3 offset = node.position - point;
    const double along = offset.dot(normal) - face;
    if (along >= depth) continue;
    const Vec3 across = offset - normal * offset.dot(normal);
    const double side = std::max(0.0, (across.length() - width) / width);
    if (side >= 1) continue;
    const double weight = (1 - side * side) * (1 - side * side);
    // Buckled, not planed: each node stops a little short or long of it.
    const double wobble = 1 + .12 * std::sin(node.rest.x * 23.1 + node.rest.y * 17.3 + node.rest.z * 11.7);
    const double move = (depth * wobble - along) * weight;
    if (move <= 0) continue;
    node.position += normal * move;
    node.velocity += normal * (velocity * weight);
  }
  keep_out_of_obstacles();
  yield_beams();
  active_ = true;
  age_ = quiet_ = 0;
}

void DeformationCage::set_obstacles(std::vector<std::pair<Vec3, Vec3>> boxes) {
  obstacles_ = std::move(boxes);
}

void DeformationCage::keep_out_of_obstacles() {
  const auto inside = [](const Vec3& p, const Vec3& lo, const Vec3& hi) {
    return p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && p.z > lo.z && p.z < hi.z;
  };
  for (const auto& [lo, hi] : obstacles_)
    for (auto& n : nodes_) {
      Vec3& p = n.position;
      // A node whose rest place is already inside (the cage is a box round
      // the whole body; the engine and the wheels sit within it) is not
      // pushed: an obstacle only stops what the dent drives into it.
      if (!inside(p, lo, hi) || inside(n.rest, lo, hi)) continue;
      // Out by the nearest face, the side the node came in from.
      const double out[6] = {p.x - lo.x, hi.x - p.x, p.y - lo.y, hi.y - p.y, p.z - lo.z, hi.z - p.z};
      int face = 0;
      for (int k = 1; k < 6; ++k)
        if (out[k] < out[face]) face = k;
      switch (face) {
        case 0: p.x = lo.x; break;
        case 1: p.x = hi.x; break;
        case 2: p.y = lo.y; break;
        case 3: p.y = hi.y; break;
        case 4: p.z = lo.z; break;
        default: p.z = hi.z; break;
      }
    }
}

bool DeformationCage::use_ror() {
  static const bool ror = [] {
    const char* xpbd = std::getenv("SLRR_CAGE_XPBD");
    return !(xpbd && *xpbd && *xpbd != '0');
  }();
  return ror;
}

void DeformationCage::ror_configure() {
  int mounts = 0;
  for (const auto& node : nodes_) mounts = std::max(mounts, node.mount + 1);
  mounts = std::min(mounts, RorSoftBody::kMaxMounts);
  const double mass = static_cast<double>(nodes_.size()) / inverse_mass_;
  if (!ror_.configure(int(nodes_.size()), int(beams_.size()), mounts, mass)) return;
  for (int m = 0; m < mounts; ++m) {
    double* record = ror_.mount_data.data() + m * ror_.mount_stride();
    int count = 0;
    for (size_t i = 0; i < nodes_.size(); ++i)
      if (nodes_[i].mount == m) record[4 + count++] = double(i);
    record[3] = count;
  }
  // No ground plane of its own: the floor comes as contact planes.
  for (auto& g : ror_.ground) g = -1e9;
  ror_ready_ = true;
}

// One cage step on the Rigs of Rods beams (#580): the nodes and beams go in,
// advance_ror runs its sub-steps (explicit beam forces, plastic yield, the
// mounts as stiff springs to their rest places), and come back out. The
// floor is a contact plane per node, held as deep as the node's rest place
// already is (a car on its rims), and the hard parts are kept out after.
double DeformationCage::step_ror(const GroundContact& ground) {
  const double dt = 1.0 / kRate;
  if (!ror_ready_) ror_configure();
  if (!ror_ready_) return 0;
  const size_t n = nodes_.size();
  for (size_t i = 0; i < n; ++i) {
    const auto& node = nodes_[i];
    const double p[3] = {node.position.x, node.position.y, node.position.z};
    const double v[3] = {node.velocity.x, node.velocity.y, node.velocity.z};
    const double r[3] = {node.rest.x, node.rest.y, node.rest.z};
    for (int a = 0; a < 3; ++a) {
      ror_.positions[i * 3 + a] = p[a];
      ror_.velocities[i * 3 + a] = v[a];
      ror_.rest[i * 3 + a] = r[a];
      ror_.anchor_velocity[i * 3 + a] = 0;
    }
    double* plane = ror_.planes.data() + i * RorSoftBody::kPlaneStride;
    for (int k = 0; k < RorSoftBody::kPlaneStride; ++k) plane[k] = 0;
    if (ground) {
      Vec3 point, normal;
      if (ground(node.position, point, normal) && normal.length() > .5) {
        normal = normal.normalized();
        const double allowed = std::max(0.0, (point - node.rest).dot(normal));
        plane[0] = normal.x;
        plane[1] = normal.y;
        plane[2] = normal.z;
        plane[3] = normal.dot(point) - allowed;
        plane[7] = 1;
      }
    }
  }
  for (size_t b = 0; b < beams_.size(); ++b) {
    double* record = ror_.beam_data.data() + b * RorSoftBody::kBeamStride;
    record[0] = beams_[b].a;
    record[1] = beams_[b].b;
    record[2] = beams_[b].original;
    record[3] = beams_[b].rest;
    record[5] = 1 / beams_[b].compliance;
  }
  const bool attached = !released_;
  const double strength = mount_strength_ > 0 ? mount_strength_ : 1e15;
  if (!ror_.advance_ror(dt, 0, attached, yield_, strength)) {
    // A non-finite result: keep the shape as it was, at rest.
    for (auto& node : nodes_) node.velocity = {};
    return 0;
  }
  if (mount_strength_ > 0 && ror_.mounts() > 0 && ror_.mount_data[0]) released_ = true;
  double peak_speed = 0;
  for (size_t i = 0; i < n; ++i) {
    auto& node = nodes_[i];
    node.previous = node.position;
    node.position = {ror_.positions[i * 3], ror_.positions[i * 3 + 1], ror_.positions[i * 3 + 2]};
    node.velocity = {ror_.velocities[i * 3], ror_.velocities[i * 3 + 1], ror_.velocities[i * 3 + 2]};
  }
  for (size_t b = 0; b < beams_.size(); ++b)
    beams_[b].rest = ror_.beam_data[b * RorSoftBody::kBeamStride + 3];
  for (int i : hood_stops_) {
    if (i < 0) continue;
    auto& node = nodes_[i];
    const Vec3 delta = node.position - node.rest;
    if (delta.x * delta.x + delta.z * delta.z < .08 * .08) node.position.y = std::max(node.position.y, node.rest.y);
  }
  keep_out_of_obstacles();
  for (auto& node : nodes_) {
    node.velocity = (node.position - node.previous) / dt;
    peak_speed = std::max(peak_speed, node.velocity.length());
  }
  return peak_speed;
}

double DeformationCage::step(const GroundContact& ground) {
  if (use_ror()) return step_ror(ground);
  const double dt = 1.0 / kRate;
  const double dt2 = dt * dt;
  const double damping = std::exp(-14 * dt);
  for (auto& n : nodes_) {
    n.previous = n.position;
    n.position += n.velocity * (dt * damping);
    n.lambda = {};
    n.floor_normal = {};
    if (ground && !n.fixed) ground(n.position, n.floor_point, n.floor_normal);
  }
  for (auto& b : beams_) b.lambda = 0;
  for (int iteration = 0; iteration < 12; ++iteration) {
    for (auto& beam : beams_) {
      auto& a = nodes_[beam.a];
      auto& b = nodes_[beam.b];
      const Vec3 delta = a.position - b.position;
      const double length = delta.length();
      if (length <= 1e-10) continue;
      const double alpha = beam.compliance / dt2;
      const double dl = (-(length - beam.rest) - alpha * beam.lambda) /
                        (2 * inverse_mass_ + alpha);
      beam.lambda += dl;
      const Vec3 correction = delta * (inverse_mass_ * dl / length);
      a.position += correction;
      b.position += -correction;
    }
    for (auto& n : nodes_) {
      if (!n.fixed) continue;
      const double alpha = 1e-7 / dt2;
      const Vec3 dl = (n.rest - n.position - n.lambda * alpha) /
                      (inverse_mass_ + alpha);
      n.lambda += dl;
      n.position += dl * inverse_mass_;
    }
    for (int i : hood_stops_) {
      if (i < 0) continue;
      auto& n = nodes_[i];
      const Vec3 delta = n.position - n.rest;
      if (delta.x * delta.x + delta.z * delta.z < .08 * .08)
        n.position.y = std::max(n.position.y, n.rest.y);
    }
    if (ground) {
      // The floor stops a node the crush drives into it, but does not dent
      // the shell by itself: a node whose rest place is already below the
      // floor (a car sitting low on its rims) may stay that deep. Pushing it
      // out fed the dent back into the wheel bend, which sank the car more.
      for (auto& n : nodes_) {
        const double depth = (n.floor_point - n.position).dot(n.floor_normal);
        const double allowed = std::max(0.0, (n.floor_point - n.rest).dot(n.floor_normal));
        if (depth > allowed) n.position += n.floor_normal * (depth - allowed);
      }
    }
    keep_out_of_obstacles();
  }
  if (mount_strength_ > 0 && !released_) {
    double load = impact_load_;
    for (const auto& node : nodes_)
      if (node.fixed) load += node.lambda.length() / dt2;
    // The reference's two overloaded 240 Hz ticks equal one driving step.
    released_ = load > mount_strength_;
    impact_load_ = 0;
  }
  yield_beams();
  double peak_speed = 0;
  for (auto& n : nodes_) {
    n.velocity = (n.position - n.previous) / dt;
    peak_speed = std::max(peak_speed, n.velocity.length());
  }
  return peak_speed;
}

void DeformationCage::yield_beams() {
  const double dt = 1.0 / kRate;
  for (auto& b : beams_) {
    const double length = (nodes_[b.a].position - nodes_[b.b].position).length();
    const double strain = (length - b.rest) / b.original;
    if (std::abs(strain) > yield_)
      b.rest = std::clamp(b.rest + std::copysign((std::abs(strain) - yield_) *
                                   b.original * std::min(1., plastic_rate_ * dt), strain),
                          b.original * .5, b.original * 1.5);
  }
}

std::string DeformationCage::serialize() const {
  std::ostringstream out;
  out.precision(6);
  const Vec3 maximum = minimum_ + extent_;
  out << "cage2 " << nx_ << ' ' << ny_ << ' ' << nz_ << ' ' << (panel_ ? 1 : 0) << ' ' << (hood_ ? 1 : 0) << ' ' << mass_ << ' ' << minimum_.x << ' '
      << minimum_.y << ' ' << minimum_.z << ' ' << maximum.x << ' ' << maximum.y << ' ' << maximum.z << ' '
      << mount_.x << ' ' << mount_.y << ' ' << mount_.z << ' ' << nodes_.size();
  for (const auto& n : nodes_) {
    const Vec3 d = n.position - n.rest;
    out << ' ' << d.x << ' ' << d.y << ' ' << d.z;
  }
  return out.str();
}

std::unique_ptr<DeformationCage> DeformationCage::restore(const std::string& text) {
  std::istringstream in(text);
  std::string tag;
  std::array<int, 3> grid{};
  int panel = 0, hood = 0;
  double mass = 0;
  Vec3 lo, hi, mount;
  size_t count = 0;
  if (!(in >> tag) || tag != "cage2" || !(in >> grid[0] >> grid[1] >> grid[2]) || grid[0] < 2 || grid[1] < 2 ||
      grid[2] < 2 || grid[0] > 32 || grid[1] > 32 || grid[2] > 32 ||
      !(in >> panel >> hood >> mass >> lo.x >> lo.y >> lo.z >> hi.x >> hi.y >> hi.z >> mount.x >> mount.y >>
        mount.z >> count))
    return nullptr;
  auto cage = panel ? std::make_unique<DeformationCage>(lo, hi, mass, mount, hood != 0, grid)
                    : std::make_unique<DeformationCage>(lo, hi, mass, grid);
  if (count != cage->nodes_.size()) return nullptr;
  for (auto& n : cage->nodes_) {
    Vec3 d;
    if (!(in >> d.x >> d.y >> d.z) || !std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z))
      return nullptr;
    n.position = n.previous = n.rest + d;
  }
  // The saved shape is the plastic one: every beam rests at its length.
  for (auto& b : cage->beams_)
    b.rest = std::clamp((cage->nodes_[b.a].position - cage->nodes_[b.b].position).length(), b.original * .5,
                        b.original * 1.5);
  return cage;
}

bool DeformationCage::advance(unsigned steps, const GroundContact& ground) {
  if (!steps || !active_) return false;
  constexpr double cage_step = 1.0 / kRate;
  // At most a quarter second per call, like a stalled frame.
  clock_ = std::min(clock_ + steps * VehicleDynamics::timestep, .25);
  bool ran = false;
  while (clock_ + 1e-9 >= cage_step && active_) {
    clock_ -= cage_step;
    ran = true;
    const double speed = step(ground);
    ++age_;
    quiet_ = speed < .03 ? quiet_ + 1 : 0;
    if (released_ || (age_ >= kRate / 2 && quiet_ >= kRate / 5)) {
      active_ = false;
      clock_ = 0;
      for (auto& node : nodes_) node.velocity = {};
    }
  }
  return ran;
}

float DeformationCage::condition() const {
  double strain2 = 0;
  for (const auto& beam : beams_) {
    const double strain = (beam.rest - beam.original) / beam.original;
    strain2 += strain * strain;
  }
  const double scaled = std::sqrt(strain2 / static_cast<double>(beams_.size())) / .02;
  return static_cast<float>(1 / (1 + scaled * scaled));
}

void DeformationCage::node_bounds(Vec3& lo, Vec3& hi) const {
  lo = {1e30, 1e30, 1e30};
  hi = {-1e30, -1e30, -1e30};
  for (const auto& node : nodes_) {
    lo = {std::min(lo.x, node.position.x), std::min(lo.y, node.position.y),
          std::min(lo.z, node.position.z)};
    hi = {std::max(hi.x, node.position.x), std::max(hi.y, node.position.y),
          std::max(hi.z, node.position.z)};
  }
}

Vec3 DeformationCage::displacement(Vec3 point) const {
  const Vec3 relative = point - minimum_;
  const auto coordinate = [](double t, int count) {
    return std::clamp(t * (count - 1), 0., double(count - 1));
  };
  const double px = coordinate(relative.x / extent_.x, nx_);
  const double py = coordinate(relative.y / extent_.y, ny_);
  const double pz = coordinate(relative.z / extent_.z, nz_);
  const int x = std::min(int(px), nx_ - 2), y = std::min(int(py), ny_ - 2), z = std::min(int(pz), nz_ - 2);
  Vec3 sum;
  for (int dz = 0; dz <= 1; ++dz)
    for (int dy = 0; dy <= 1; ++dy)
      for (int dx = 0; dx <= 1; ++dx) {
        const auto& node = nodes_[index(x + dx, y + dy, z + dz)];
        const double weight = (dx ? px - x : 1 - px + x) * (dy ? py - y : 1 - py + y) *
                              (dz ? pz - z : 1 - pz + z);
        sum += (node.position - node.rest) * weight;
      }
  return sum;
}

// SLRR_rev deformed-frame.ts. Displacement preserves the material probe's
// original offset when its binding lies outside the cage.
Matrix DeformationCage::carry_frame(const Matrix& original) const {
  const Vec3 origin{original[12], original[13], original[14]};
  const Vec3 moved = origin + displacement(origin);
  const auto probe = [&](int column) {
    const Vec3 axis{original[column], original[column + 1], original[column + 2]};
    const Vec3 point = origin + axis * .1;
    return point + displacement(point) - moved;
  };
  const Vec3 x = probe(0).normalized();
  const Vec3 up = probe(4);
  const Vec3 y = (up - x * up.dot(x)).normalized();
  const Vec3 z = x.cross(y);
  if (z.dot(z) < .5) return original;
  return {float(x.x), float(x.y), float(x.z), 0,
          float(y.x), float(y.y), float(y.z), 0,
          float(z.x), float(z.y), float(z.z), 0,
          float(moved.x), float(moved.y), float(moved.z), 1};
}

}  // namespace slrr::physics
