#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace slrr::prop_visibility {

using Point = std::array<float, 3>;
using Matrix = std::array<float, 16>;

struct Box {
  Point center{}, half{};
  bool valid = false;
};

inline bool affine(const Matrix& m) {
  return m[3] == 0.f && m[7] == 0.f && m[11] == 0.f && m[15] == 1.f;
}

// Near leaves can reject large amounts of shaded foliage. Preserve the
// order of overlapping boxes, including exact ties under reversed Z.
// Only move a placement across its immediate predecessor if the entire
// box is closer by the same margin as for wall occlusion below.
template <class Placement>
void nearer_first(const Box& box, const float* view, std::vector<const Placement*>& list) {
  if (!box.valid || !view || list.size() < 2) return;
  thread_local std::vector<float> nearest;
  nearest.resize(list.size());
  // Keep work linear even for a large, completely reversed list.
  std::size_t budget = 8 * list.size();
  for (std::size_t i = 0; i < list.size() && budget; ++i) {
    const auto* item = list[i];
    const auto& m = item->transform;
    if (!affine(m)) break;
    // Project local half axes on the actual camera depth row. This
    // includes off-centre pivots, reflections and nonuniform scale.
    float z = view[14], extent = 0.f;
    for (int k = 0; k < 3; ++k) {
      const float scale = view[2]*m[4*k] + view[6]*m[4*k+1] + view[10]*m[4*k+2];
      z += view[4*k+2]*m[12+k] + scale*box.center[k];
      extent += std::abs(scale)*box.half[k];
    }
    if (!std::isfinite(z) || !std::isfinite(extent)) break;
    std::size_t j = i;
    if (z + extent <= 200.f) {
      while (j && budget && nearest[j-1] > z + extent + 8.f) {
        nearest[j] = nearest[j-1];
        list[j] = list[j-1];
        --j;
        --budget;
      }
    }
    nearest[j] = z - extent;
    list[j] = item;
  }
}

struct Face {
  Point a, b, c;
  bool two_sided;

  float area_squared() const {
    Point u, v;
    for (int i = 0; i < 3; ++i) {
      u[i] = b[i] - a[i];
      v[i] = c[i] - a[i];
    }
    const float x = u[1]*v[2] - u[2]*v[1], y = u[2]*v[0] - u[0]*v[2], z = u[0]*v[1] - u[1]*v[0];
    return .25f * (x*x + y*y + z*z);
  }
};

// A triangle hides a box only if the whole box lies beyond the farthest
// vertex and strictly inside all three edges. Never combine coverage
// across two triangles, even when they appear to share an edge.
class Occluders {
  struct Plane {
    float x, y, z, d;
    bool contains(const Point& p, const Point& r) const {
      return p[0]*x + p[1]*y + p[2]*z + d > r[0]*std::abs(x) + r[1]*std::abs(y) + r[2]*std::abs(z);
    }
  };
  struct Barrier {
    float score = .001f;
    Plane planes[4]{};
  };
  // The budget bounds the work per placement. Empty planes exclude nothing.
  std::array<Barrier, 3> best_{};
  const float* clip_;
  float guard_x_, guard_y_;

  static Point transform(const Point& p, const Matrix& m) {
    Point q;
    for (int i = 0; i < 3; ++i)
      q[i] = p[0]*m[i] + p[1]*m[i+4] + p[2]*m[i+8] + m[i+12];
    return q;
  }
  // Pull a*x + b*y + c*w + d > 0 from clip space into render space.
  // Leave an additional 10 cm of slack for transform roundoff.
  Plane plane(float a, float b, float c, float d) const {
    const auto coeff = [&](int k) { return a*clip_[k] + b*clip_[k+1] + c*clip_[k+3]; };
    const float x = coeff(0), y = coeff(4), z = coeff(8);
    return {x, y, z, coeff(12) + d - .1f * std::sqrt(x*x + y*y + z*z)};
  }

 public:
  // Use only the world's reversed perspective projection, with near >=
  // 25 mm. Other cameras and small insets can always draw the full list.
  static bool supported(const float* proj, unsigned width, unsigned height) {
    return proj && width >= 320 && height >= 180 && proj[11] == 1.f && proj[15] == 0.f &&
           proj[2] == 0.f && proj[3] == 0.f && proj[6] == 0.f && proj[7] == 0.f &&
           proj[10] <= 0.f && proj[14] >= .025f * (1.f - proj[10]);
  }

  Occluders(const float* clip, unsigned width, unsigned height)
      : clip_(clip), guard_x_(4.f / width), guard_y_(4.f / height) {}

  void consider(const Face& face, const Matrix& m) {
    if (!affine(m)) return;
    struct Projected { float x, y; };
    Projected q[3];
    const Point points[] = {face.a, face.b, face.c};
    float farthest = 0.f;
    for (int i = 0; i < 3; ++i) {
      const auto p = transform(points[i], m);
      const auto dot = [&](int k) {
        return p[0]*clip_[k] + p[1]*clip_[k+4] + p[2]*clip_[k+8] + clip_[k+12];
      };
      const float w = dot(3), z = dot(2);
      if (!(w > 1.f && w < 200.f && z > w*.00001f && z < w*.999f)) return;
      farthest = std::max(farthest, w);
      q[i] = {dot(0) / w, dot(1) / w};
    }
    const auto& [ax, ay] = q[0];
    const auto& [bx, by] = q[1];
    const auto& [cx, cy] = q[2];
    // Match BGFX_STATE_CULL_CW after all transforms, including mirrors.
    const float area = (bx-ax)*(cy-ay) - (by-ay)*(cx-ax);
    if (!std::isfinite(area) || (!face.two_sided && area <= 0.f)) return;
    const float dx = std::min({1.f, std::max({ax,bx,cx})}) - std::max(-1.f, std::min({ax,bx,cx}));
    const float dy = std::min({1.f, std::max({ay,by,cy})}) - std::max(-1.f, std::min({ay,by,cy}));
    if (dx <= 0.f || dy <= 0.f) return;
    const float score = std::min(std::abs(area), 2.f*dx*dy);
    auto slot = std::min_element(best_.begin(), best_.end(),
                                 [](const auto& a, const auto& b) { return a.score < b.score; });
    if (score <= slot->score) return;
    if (area < 0.f) std::swap(q[1], q[2]);
    slot->score = score;
    // At 200 m with a 25 mm near plane, 8 m leaves over 80 D24 steps
    // even before the tighter near/far and subpixel raster checks.
    slot->planes[0] = plane(0.f, 0.f, 1.f, -farthest - 8.f);
    for (int i = 0; i < 3; ++i) {
      const auto& p = q[i];
      const auto& t = q[(i+1)%3];
      const float a = p.y - t.y, b = t.x - p.x;
      // Inset each edge by two viewport pixels on each axis.
      const float margin = std::abs(a)*guard_x_ + std::abs(b)*guard_y_;
      slot->planes[i+1] = plane(a, b, -a*p.x - b*p.y - margin, 0.f);
    }
  }

  bool hidden(const Box& box, const Matrix& m) const {
    if (!box.valid || !affine(m)) return false;
    const Point p = transform(box.center, m);
    Point r;
    for (int i = 0; i < 3; ++i)
      r[i] = std::abs(m[i])*box.half[0] + std::abs(m[i+4])*box.half[1] + std::abs(m[i+8])*box.half[2];
    for (const auto& obj : best_) {
      const auto& e = obj.planes;
      if (e[0].contains(p,r) && e[1].contains(p,r) && e[2].contains(p,r) && e[3].contains(p,r))
        return true;
    }
    return false;
  }
};
}  // namespace slrr::prop_visibility
