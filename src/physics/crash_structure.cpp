// SPDX-License-Identifier: GPL-3.0-only
// Structured crash damage (#576): see include/slrr/crash_structure.hpp.
#include "slrr/crash_structure.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace slrr::physics {
namespace {
// Entry and exit distances of the line point + t direction through the box
// grown by `radius`; false when it misses or lies wholly behind the point.
bool through_box(const CrashMember &m, Vec3 point, Vec3 direction, double radius, double &enter,
                 double &exit) {
  const double lo[3] = {m.minimum.x - radius, m.minimum.y - radius, m.minimum.z - radius};
  const double hi[3] = {m.maximum.x + radius, m.maximum.y + radius, m.maximum.z + radius};
  const double p[3] = {point.x, point.y, point.z}, d[3] = {direction.x, direction.y, direction.z};
  enter = -std::numeric_limits<double>::infinity();
  exit = std::numeric_limits<double>::infinity();
  for (int axis = 0; axis < 3; ++axis) {
    if (std::abs(d[axis]) < 1e-9) {
      if (p[axis] < lo[axis] || p[axis] > hi[axis]) return false;
      continue;
    }
    double a = (lo[axis] - p[axis]) / d[axis], b = (hi[axis] - p[axis]) / d[axis];
    if (a > b) std::swap(a, b);
    enter = std::max(enter, a);
    exit = std::min(exit, b);
    if (enter > exit) return false;
  }
  return exit > 0;
}
}  // namespace

// The crush advances along the push. At each depth every deformable member
// the front has reached and that still has travel left resists together
// (their forces add: the skin and the rails under it crush side by side, not
// one after the other); a member joins when the front reaches its face and
// drops out once crushed through. Empty space between members crushes for
// free. A hard member's face stops the dent: the energy left then strikes
// it, and the members behind it go on taking it without deepening the dent.
// The cabin takes whatever is left.
CrashResult crash_load_path(std::vector<CrashMember> &members, Vec3 point, Vec3 direction,
                            double energy, double radius) {
  CrashResult result;
  if (!(energy > 0) || direction.length() < 1e-9) return result;
  direction = direction.normalized();
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  struct Hit {
    size_t member;
    double enter, exit;
    double energy = 0, crush = 0;
    bool struck = false, used = false;
  };
  std::vector<Hit> hits;
  for (size_t i = 0; i < members.size(); ++i) {
    double enter = 0, exit = 0;
    // Within `radius` of the push's line (the box grown by it), but met at
    // the box's own face along the push: the radius widens the path, it does
    // not bring a member nearer.
    if (!through_box(members[i], point, direction, radius, enter, exit)) continue;
    const auto &m = members[i];
    double near = std::numeric_limits<double>::infinity(), far = -near;
    for (int k = 0; k < 8; ++k) {
      const Vec3 c{k & 1 ? m.maximum.x : m.minimum.x, k & 2 ? m.maximum.y : m.minimum.y,
                   k & 4 ? m.maximum.z : m.minimum.z};
      const double t = (c - point).dot(direction);
      near = std::min(near, t);
      far = std::max(far, t);
    }
    if (far <= 0) continue;
    hits.push_back({i, std::max(0.0, near), far});
  }
  std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.enter < b.enter; });
  const auto room = [&](const Hit &h) {
    const auto &m = members[h.member];
    return m.kind == CrashMember::Kind::Cabin ? kInfinity : std::max(0.0, m.travel - m.crushed);
  };
  double left = energy, x = 0, limit = kInfinity;
  // The air before the first member is not a dent: the point lies on the
  // body's surface, so the crush starts where a member does.
  const double start = hits.empty() ? 0.0 : hits.front().enter;
  x = start;
  for (int guard = 0; guard < 512 && left > 1e-6; ++guard) {
    // The members resisting at this depth, and the next event.
    double force = 0, next = kInfinity;
    for (auto &h : hits) {
      const auto &m = members[h.member];
      if (m.kind == CrashMember::Kind::Hard) {
        if (!h.struck && h.enter > x + 1e-9) next = std::min(next, h.enter);
        continue;
      }
      if (!(m.force > 0)) continue;
      if (h.enter > x + 1e-9) {
        next = std::min(next, h.enter);
        continue;
      }
      const double r = room(h);
      if (r <= 1e-9) continue;
      force += m.force;
      next = std::min(next, x + r);
    }
    // A hard face reached: it is struck once by all that is left.
    bool hit_hard = false;
    for (auto &h : hits)
      if (members[h.member].kind == CrashMember::Kind::Hard && !h.struck && h.enter <= x + 1e-9) {
        // A hard part on mounts (the engine, a wheel) is pushed back by its
        // travel before it stops the dent; a seat stops it at once.
        h.struck = h.used = true;
        h.energy = left;
        // Past its free travel, a hard part with a push force (the engine
        // shoved toward the firewall) lets the dent go on by what is left
        // over that force, up to 1.3 times that travel; the members round
        // it keep taking the energy as the dent goes on.
        const auto &hard = members[h.member];
        const double extra =
            hard.force > 0 ? std::min(left / hard.force, 1.3 * std::max(0.0, hard.travel)) : 0.0;
        limit = std::min(limit, h.enter + std::max(0.0, hard.travel) + extra);
        hit_hard = true;
      }
    if (hit_hard) continue;
    if (force <= 0) {
      if (next == kInfinity) break;  // nothing left on the path
      x = next;                      // empty space crushes for free
      continue;
    }
    const double dx = std::min(next - x, left / force);
    for (auto &h : hits) {
      auto &m = members[h.member];
      if (m.kind == CrashMember::Kind::Hard || !(m.force > 0) || h.enter > x + 1e-9 || room(h) <= 1e-9)
        continue;
      m.crushed += dx;
      h.crush += dx;
      h.energy += m.force * dx;
      h.used = true;
      if (m.kind == CrashMember::Kind::Cabin) result.cabin += m.force * dx;
    }
    left -= force * dx;
    x += dx;
  }
  result.cabin += std::max(0.0, left);
  result.depth = std::max(0.0, std::min(x, limit) - start);
  result.absorbed = energy - std::max(0.0, left);
  for (const auto &h : hits)
    if (h.used) result.shares.push_back({h.member, h.energy, h.crush, h.enter});
  return result;
}

}  // namespace slrr::physics
