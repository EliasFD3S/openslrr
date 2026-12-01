// scx_smooth_normals (#593): seam copies with split normals inside a gently
// bent panel get one smooth normal, and a 90 degree crease stays sharp.
#include "slrr/scx_mesh.hpp"

#include <cmath>
#include <cstdio>

namespace {

int failed = 0;

void check(bool ok, const char* what) {
  std::printf("%s: %s\n", what, ok ? "PASS" : "FAIL");
  if (!ok) ++failed;
}

void vertex(slrr::ScxGeometry& g, float x, float y, float z, float nx, float ny, float nz) {
  g.positions.insert(g.positions.end(), {x, y, z});
  const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
  g.normals.insert(g.normals.end(), {nx / l, ny / l, nz / l});
}

float dot(const slrr::ScxGeometry& g, size_t a, size_t b) {
  return g.normals[a * 3] * g.normals[b * 3] + g.normals[a * 3 + 1] * g.normals[b * 3 + 1] +
         g.normals[a * 3 + 2] * g.normals[b * 3 + 2];
}

}  // namespace

int main() {
  // Two quads hinged 30 degrees along x = 1, each flat-shaded with its own
  // copies of the hinge vertices (1, 2 on the left, 4, 5 on the right).
  slrr::ScxGeometry bent;
  const float s = std::sin(30.f * 3.14159265f / 180.f), c = std::cos(30.f * 3.14159265f / 180.f);
  vertex(bent, 0, 0, 0, 0, 0, 1), vertex(bent, 1, 0, 0, 0, 0, 1);
  vertex(bent, 1, 1, 0, 0, 0, 1), vertex(bent, 0, 1, 0, 0, 0, 1);
  vertex(bent, 1, 0, 0, s, 0, c), vertex(bent, 1, 1, 0, s, 0, c);
  vertex(bent, 1 + c, 1, -s, s, 0, c), vertex(bent, 1 + c, 0, -s, s, 0, c);
  bent.indices = {0, 1, 2, 0, 2, 3, 4, 7, 6, 4, 6, 5};
  slrr::scx_smooth_normals(bent, 60.f);
  check(dot(bent, 1, 4) > .9999f && dot(bent, 2, 5) > .9999f, "hinge copies share one normal");
  check(bent.normals[1 * 3] > .1f && bent.normals[1 * 3] < s - .1f, "hinge normal lies between the faces");
  check(bent.normals[0 * 3 + 2] > .9999f, "far edge keeps its face normal");

  // The same hinge at 90 degrees is a real edge.
  slrr::ScxGeometry crease;
  vertex(crease, 0, 0, 0, 0, 0, 1), vertex(crease, 1, 0, 0, 0, 0, 1);
  vertex(crease, 1, 1, 0, 0, 0, 1), vertex(crease, 0, 1, 0, 0, 0, 1);
  vertex(crease, 1, 0, 0, 1, 0, 0), vertex(crease, 1, 1, 0, 1, 0, 0);
  vertex(crease, 1, 1, -1, 1, 0, 0), vertex(crease, 1, 0, -1, 1, 0, 0);
  crease.indices = {0, 1, 2, 0, 2, 3, 4, 7, 6, 4, 6, 5};
  slrr::scx_smooth_normals(crease, 60.f);
  check(crease.normals[1 * 3 + 2] > .9999f && crease.normals[4 * 3] > .9999f, "crease stays sharp");
  return failed ? 1 : 0;
}
