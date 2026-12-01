// SPDX-License-Identifier: GPL-3.0-only
// Soft-body panel solver (#571): see include/slrr/ror_soft_body.hpp and
// NOTICE.md. Adapted from SLRR_rev native/soft-body/solver.cpp at
// 33fc65e099bfe96e2d51c94674ef82255403cca9; the equations are unchanged, the
// global WebAssembly state became the members of one instance per panel.
#include "slrr/ror_soft_body.hpp"

#include <cmath>
#include <limits>

namespace slrr::physics {
namespace {
double absolute(double v) { return v < 0 ? -v : v; }
double maximum(double a, double b) { return a > b ? a : b; }
double minimum(double a, double b) { return a < b ? a : b; }
double norm(double x, double y, double z) {
  const double scale = maximum(absolute(x), maximum(absolute(y), absolute(z)));
  if (scale == 0) return 0;
  x /= scale;
  y /= scale;
  z /= scale;
  return scale * std::sqrt(x * x + y * y + z * z);
}
}  // namespace

bool RorSoftBody::configure(int n, int b, int m, double mass) {
  if (n <= 0 || n > kMaxNodes || b < 0 || b > kMaxBeams || m < 0 || m > kMaxMounts ||
      !std::isfinite(mass) || mass <= 0)
    return false;
  nodes_ = n;
  beam_count_ = b;
  mount_count_ = m;
  mount_stride_ = n + 4;
  inverse_mass_ = n / mass;
  const size_t xyz = static_cast<size_t>(n) * 3;
  for (auto *buffer : {&positions, &rest, &velocities, &previous, &anchor_lambda, &incoming,
                       &anchor_velocity})
    buffer->assign(xyz, 0.0);
  ground.assign(static_cast<size_t>(n), 0.0);
  beam_data.assign(static_cast<size_t>(b) * kBeamStride, 0.0);
  mount_data.assign(static_cast<size_t>(m) * mount_stride_, 0.0);
  boxes.assign(static_cast<size_t>(kMaxBoxes) * kBoxStride, 0.0);
  planes.assign(static_cast<size_t>(n) * kPlaneStride, 0.0);
  ror_forces_.assign(xyz, 0.0);
  ror_rest_.assign(xyz, 0.0);
  ror_damping_.assign(static_cast<size_t>(b), 0.0);
  ror_mount_load_.assign(static_cast<size_t>(m), 0.0);
  ror_ground_.assign(static_cast<size_t>(n), 0.0);
  ror_plane_offset_.assign(static_cast<size_t>(n), 0.0);
  ror_node_k_.assign(static_cast<size_t>(n), 0.0);
  ror_node_d_.assign(static_cast<size_t>(n), 0.0);
  return true;
}

bool RorSoftBody::set_colliders(int count) {
  box_count = count <= kMaxBoxes ? count : 0;
  return count >= 0 && count <= kMaxBoxes;
}

void RorSoftBody::predict(double dt, double gravity, bool attached) {
  const double damping = std::exp(-(attached ? 2.0 : 0.25) * dt);
  for (int i = 0; i < nodes_ * 3; ++i) {
    previous[i] = positions[i];
    anchor_lambda[i] = 0;
  }
  for (int i = 0; i < nodes_ * 3; i += 3) {
    velocities[i + 1] -= gravity * dt;
    for (int axis = 0; axis < 3; ++axis) {
      const int j = i + axis;
      const double target = attached ? anchor_velocity[j] : 0;
      positions[j] += (target + (velocities[j] - target) * damping) * dt;
      incoming[j] = (positions[j] - previous[j]) / dt;
      anchor_velocity[j] = 0;
    }
  }
  for (int b = 0; b < beam_count_; ++b) beam_data[b * kBeamStride + 4] = 0;
}

void RorSoftBody::solve_constraints(double dt) {
  const double dt2 = dt * dt, inv = inverse_mass_;
  for (int index = 0; index < beam_count_; ++index) {
    double *b = beam_data.data() + index * kBeamStride;
    const int a = int(b[0]) * 3, c = int(b[1]) * 3;
    const double dx = positions[a] - positions[c], dy = positions[a + 1] - positions[c + 1],
                 dz = positions[a + 2] - positions[c + 2];
    const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (length < 1e-10) continue;
    const double alpha = 1 / b[5] / dt2,
                 dl = (-(length - b[3]) - alpha * b[4]) / (2 * inv + alpha), s = inv * dl / length;
    b[4] += dl;
    positions[a] += dx * s;
    positions[a + 1] += dy * s;
    positions[a + 2] += dz * s;
    positions[c] -= dx * s;
    positions[c + 1] -= dy * s;
    positions[c + 2] -= dz * s;
  }
  for (int index = 0; index < mount_count_; ++index) {
    double *m = mount_data.data() + index * mount_stride_;
    if (m[0]) continue;
    for (int node = 0; node < int(m[3]); ++node)
      for (int axis = 0; axis < 3; ++axis) {
        const int i = int(m[4 + node]) * 3 + axis;
        const double alpha = 1e-7 / dt2,
                     dl = (-(positions[i] - rest[i]) - alpha * anchor_lambda[i]) / (inv + alpha);
        anchor_lambda[i] += dl;
        positions[i] += inv * dl;
      }
  }
}

void RorSoftBody::solve_contacts() {
  for (int n = 0; n < nodes_; ++n) positions[n * 3 + 1] = maximum(ground[n], positions[n * 3 + 1]);
  for (int index = 0; index < box_count; ++index)
    for (int i = 0; i < nodes_ * 3; i += 3) {
      const double *box = boxes.data() + index * kBoxStride;
      double enter = 0, exit = 1, boundary = 0;
      int normal = -1;
      bool rejected = false;
      for (int axis = 0; axis < 3; ++axis) {
        const double delta = positions[i + axis] - previous[i + axis], from = previous[i + axis];
        if (absolute(delta) < 1e-12) {
          if (from < box[axis] || from > box[axis + 3]) {
            rejected = true;
            break;
          }
          continue;
        }
        const double a = (box[axis] - from) / delta, b = (box[axis + 3] - from) / delta;
        const double near = minimum(a, b), far = maximum(a, b);
        if (near >= enter) {
          enter = near;
          normal = axis;
          boundary = delta > 0 ? box[axis] : box[axis + 3];
        }
        exit = minimum(exit, far);
        if (enter > exit) {
          rejected = true;
          break;
        }
      }
      if (rejected) continue;
      if (!(normal >= 0 && enter >= 0 && enter <= 1 && exit >= 0)) {
        bool inside = true;
        for (int axis = 0; axis < 3; ++axis)
          if (positions[i + axis] < box[axis] || positions[i + axis] > box[axis + 3]) inside = false;
        if (!inside) continue;
        double distance = std::numeric_limits<double>::infinity();
        for (int axis = 0; axis < 3; ++axis)
          for (int side = 0; side < 2; ++side) {
            const double face = box[axis + side * 3], d = absolute(positions[i + axis] - face);
            if (d < distance) {
              distance = d;
              normal = axis;
              boundary = face;
            }
          }
      }
      positions[i + normal] = boundary;
      if (box_contact) box_contact(i, normal, boundary == box[normal] ? -1 : 1, box[6], box[7]);
    }
}

bool RorSoftBody::release_mounts(double dt, double strength) {
  bool release = false;
  for (int index = 0; index < mount_count_; ++index) {
    double *m = mount_data.data() + index * mount_stride_;
    if (m[0]) continue;
    double force = 0;
    for (int node = 0; node < int(m[3]); ++node) {
      const int i = int(m[4 + node]) * 3;
      force += norm(anchor_lambda[i], anchor_lambda[i + 1], anchor_lambda[i + 2]) / (dt * dt);
    }
    m[1] = force;
    m[2] = force > strength ? m[2] + dt : 0;
    if (m[2] >= 2.0 / 240.0) release = true;
  }
  if (release)
    for (int index = 0; index < mount_count_; ++index) mount_data[index * mount_stride_] = 1;
  return release;
}

bool RorSoftBody::finish(double dt, double yield_strain) {
  for (int index = 0; index < beam_count_; ++index) {
    double *b = beam_data.data() + index * kBeamStride;
    const int a = int(b[0]) * 3, c = int(b[1]) * 3;
    const double dx = positions[a] - positions[c], dy = positions[a + 1] - positions[c + 1],
                 dz = positions[a + 2] - positions[c + 2];
    const double length = std::sqrt(dx * dx + dy * dy + dz * dz), strain = (length - b[3]) / b[2];
    if (absolute(strain) > yield_strain)
      b[3] = maximum(b[2] * 0.5,
                     minimum(b[2] * 1.5, b[3] + (strain < 0 ? -1 : 1) * (absolute(strain) - yield_strain) *
                                                    b[2] * minimum(1, 120 * dt)));
  }
  for (int i = 0; i < nodes_ * 3; ++i) {
    velocities[i] = (positions[i] - previous[i]) / dt;
    if (!std::isfinite(positions[i])) return false;
  }
  return true;
}

// Rigs of Rods normal-beam force/plastic-yield equations and semi-implicit
// node integration, adapted from ActorForcesEuler.cpp at
// ebf31a2187bbc31a38331a86b233dfa7e60c52fb.
// Copyright 2005-2012 Pierre-Michel Ricordel, 2007-2012 Thomas Fischer,
// and the Rigs of Rods contributors. GPL-3.0-only; see LICENSE and NOTICE.md.
// SLRR supplies CFG mounts/contact planes instead of RoR rig cab definitions.
int RorSoftBody::advance_ror(double dt, double gravity, bool attached, double yield_strain,
                             double mount_strength) {
  if (!(dt > 0) || dt > .1 || nodes_ <= 0) return 0;
  const double mass = 1 / inverse_mass_;
  for (int n = 0; n < nodes_; ++n) {
    ror_node_k_[n] = 0;
    ror_node_d_[n] = 0;
  }
  for (int i = 0; i < beam_count_; ++i) {
    const double *beam = beam_data.data() + i * kBeamStride;
    const int a = int(beam[0]), b = int(beam[1]);
    const double d = .1 * std::sqrt(beam[5] * mass);
    ror_damping_[i] = d;
    ror_node_k_[a] += beam[5];
    ror_node_k_[b] += beam[5];
    ror_node_d_[a] += d;
    ror_node_d_[b] += d;
  }
  double maximum_h = .0005;
  // Generated cages can have more beams per node than authored RoR rigs.
  // Bound the explicit integration step by the combined elastic/damping load.
  for (int n = 0; n < nodes_; ++n) {
    const double a = 2 * ror_node_k_[n] * inverse_mass_, b = 4 * ror_node_d_[n] * inverse_mass_;
    if (a + b > 0) maximum_h = minimum(maximum_h, .85 * 4 / (b + std::sqrt(b * b + 8 * a)));
  }
  int steps = int(dt / maximum_h);
  if (steps * maximum_h < dt - 1e-12) ++steps;
  if (steps < 1) steps = 1;
  const double h = dt / steps, drag = std::exp(-12 * h);
  const double anchor_k = minimum(1e7, .4 * mass / (.0005 * .0005)),
               anchor_d = std::sqrt(anchor_k * mass);
  const double origin[3] = {rest[0], rest[1], rest[2]};
  // RoR integrates actor-relative positions. Keep nanometre precision here,
  // well beyond authored SCX precision, to avoid contact/yield branch flapping
  // when the same rig is translated to a different world elevation.
  for (int i = 0; i < nodes_ * 3; ++i) {
    previous[i] = positions[i];
    incoming[i] = velocities[i];
    anchor_lambda[i] = 0;
    positions[i] = std::nearbyint((positions[i] - origin[i % 3]) * 1e10) * 1e-10;
    ror_rest_[i] = std::nearbyint((rest[i] - origin[i % 3]) * 1e10) * 1e-10;
  }
  for (int n = 0; n < nodes_; ++n) {
    ror_ground_[n] = std::nearbyint((ground[n] - origin[1]) * 1e10) * 1e-10;
    const double *q = planes.data() + n * kPlaneStride;
    ror_plane_offset_[n] =
        std::nearbyint((q[3] - q[0] * origin[0] - q[1] * origin[1] - q[2] * origin[2]) * 1e10) * 1e-10;
  }

  for (int i = 0; i < mount_count_; ++i) ror_mount_load_[i] = 0;
  for (int sub = 0; sub < steps; ++sub) {
    for (int i = 0; i < nodes_ * 3; i += 3) {
      ror_forces_[i] = 0;
      ror_forces_[i + 1] = -mass * gravity;
      ror_forces_[i + 2] = 0;
    }
    for (int index = 0; index < beam_count_; ++index) {
      double *b = beam_data.data() + index * kBeamStride;
      const int a = int(b[0]) * 3, c = int(b[1]) * 3;
      const double x = positions[a] - positions[c], y = positions[a + 1] - positions[c + 1],
                   z = positions[a + 2] - positions[c + 2];
      const double length = std::sqrt(x * x + y * y + z * z);
      if (length < 1e-10) continue;
      const double inverse_length = 1 / length, extension = length - b[3], k = b[5];
      const double speed = ((velocities[a] - velocities[c]) * x + (velocities[a + 1] - velocities[c + 1]) * y +
                            (velocities[a + 2] - velocities[c + 2]) * z) *
                           inverse_length;
      const double damping = ror_damping_[index];
      double stress = -k * extension - damping * speed;
      const double yield = k * b[2] * yield_strain;
      // RoR adjusts the stress-free length at material yield, rather than
      // spending iterative position projections to impose a rigid shape.
      if (stress > yield && extension < -yield / k) {
        const double old = b[3];
        b[3] = maximum(b[2] * .2, b[3] + extension + yield / k);
        stress += k * (b[3] - old) * .5;
      } else if (stress < -yield && extension > yield / k) {
        const double old = b[3];
        b[3] = minimum(b[2] * 3, b[3] + extension - yield / k);
        stress += k * (b[3] - old) * .5;
      }
      b[4] = stress;
      const double factor = stress * inverse_length;
      ror_forces_[a] += x * factor;
      ror_forces_[a + 1] += y * factor;
      ror_forces_[a + 2] += z * factor;
      ror_forces_[c] -= x * factor;
      ror_forces_[c + 1] -= y * factor;
      ror_forces_[c + 2] -= z * factor;
    }
    if (attached)
      for (int index = 0; index < mount_count_; ++index) {
        double *m = mount_data.data() + index * mount_stride_;
        if (m[0]) continue;
        double load = 0;
        for (int n = 0; n < int(m[3]); ++n) {
          double nf[3];
          for (int axis = 0; axis < 3; ++axis) {
            const int i = int(m[4 + n]) * 3 + axis;
            const double target = ror_rest_[i] - anchor_velocity[i] * (dt - (sub + 1) * h);
            const double force =
                (target - positions[i]) * anchor_k + (anchor_velocity[i] - velocities[i]) * anchor_d;
            ror_forces_[i] += force;
            anchor_lambda[i] += force / steps;
            nf[axis] = force;
          }
          load += norm(nf[0], nf[1], nf[2]);
        }
        ror_mount_load_[index] = maximum(ror_mount_load_[index], load);
      }
    for (int i = 0; i < nodes_ * 3; i += 3) {
      for (int axis = 0; axis < 3; ++axis) {
        velocities[i + axis] += ror_forces_[i + axis] * inverse_mass_ * h;
        if (attached)
          velocities[i + axis] = anchor_velocity[i + axis] + (velocities[i + axis] - anchor_velocity[i + axis]) * drag;
        positions[i + axis] += velocities[i + axis] * h;
      }
      if (positions[i + 1] <= ror_ground_[i / 3] + 1e-9) {
        positions[i + 1] = maximum(positions[i + 1], ror_ground_[i / 3]);
        if (velocities[i + 1] < 0) velocities[i + 1] = 0;
      }
      const double *plane = planes.data() + (i / 3) * kPlaneStride;
      if (plane[7]) {
        const double offset =
            ror_plane_offset_[i / 3] -
            (plane[7] == 2 ? (plane[0] * plane[4] + plane[1] * plane[5] + plane[2] * plane[6]) * (dt - (sub + 1) * h)
                           : 0);
        const double depth = offset - plane[0] * positions[i] - plane[1] * positions[i + 1] - plane[2] * positions[i + 2];
        if (depth >= -1e-9) {
          const double vn = (velocities[i] - plane[4]) * plane[0] + (velocities[i + 1] - plane[5]) * plane[1] +
                            (velocities[i + 2] - plane[6]) * plane[2];
          for (int axis = 0; axis < 3; ++axis) {
            positions[i + axis] += plane[axis] * maximum(0, depth);
            if (vn < 0) velocities[i + axis] -= plane[axis] * vn;
          }
        }
      }
    }
  }
  bool release = false;
  // Use the mean transmitted load for sustained failure, not one microstep spike.
  // Keep a peak overload path for a genuinely severe impulse.
  for (int index = 0; index < mount_count_; ++index) {
    double *m = mount_data.data() + index * mount_stride_;
    if (m[0]) continue;
    double force = 0;
    for (int n = 0; n < int(m[3]); ++n) {
      const int i = int(m[4 + n]) * 3;
      force += norm(anchor_lambda[i], anchor_lambda[i + 1], anchor_lambda[i + 2]);
    }
    m[1] = ror_mount_load_[index];
    m[2] = force > mount_strength ? m[2] + dt : maximum(0, m[2] - 2 * dt);
    if ((m[1] > mount_strength * 3 && force > mount_strength * .5) || m[2] >= .04) release = true;
  }
  if (release)
    for (int index = 0; index < mount_count_; ++index) mount_data[index * mount_stride_] = 1;
  for (int i = 0; i < nodes_ * 3; ++i)
    if (!std::isfinite(positions[i]) || !std::isfinite(velocities[i])) return 0;
  for (int i = 0; i < nodes_ * 3; ++i) {
    positions[i] += origin[i % 3];
    ror_forces_[i] = positions[i];
  }
  solve_contacts();
  for (int i = 0; i < nodes_ * 3; ++i) velocities[i] += (positions[i] - ror_forces_[i]) / dt;
  return steps;
}

}  // namespace slrr::physics
