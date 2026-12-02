// Rebuilds the vertex normals of stock car meshes (#593).
//
//   scx_smooth_normals <source folder> <destination folder> [crease degrees]
//
// Every .scx under the source folder whose normals change is written at the
// same relative path under the destination, byte for byte except the
// normals. The patch runs it on the stock MWM `cars/racers`, `cars/traffic`,
// `cars/fake_racers` and `cars/misc` (not `cars/meshes`: LEDs, OSD quads,
// lamp glow) into the same folders of `patch/cars`. Collision meshes
// (`_phys*`) are never drawn and are skipped. The default crease is 60
// degrees: panel faces meeting at less than that shade as one smooth surface.
#include "slrr/scx_mesh.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <string>

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: scx_smooth_normals <source> <destination> [crease degrees]\n");
    return 2;
  }
  namespace fs = std::filesystem;
  const fs::path source = argv[1], destination = argv[2];
  const float crease = argc > 3 ? std::stof(argv[3]) : 60.f;
  size_t files = 0, written = 0, vertices = 0, failed = 0;
  for (const auto& entry : fs::recursive_directory_iterator(source)) {
    if (!entry.is_regular_file()) continue;
    std::string name = entry.path().filename().string();
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (name.size() < 4 || name.substr(name.size() - 4) != ".scx" ||
        name.rfind("_phys", 0) == 0)
      continue;
    ++files;
    const fs::path target = destination / fs::relative(entry.path(), source);
    const fs::path scratch = target.string() + ".tmp";
    fs::create_directories(target.parent_path());
    size_t changed = 0;
    std::string error;
    if (!slrr::scx_rewrite_smooth_normals(entry.path().string(), scratch.string(), crease,
                                          &changed, &error)) {
      std::fprintf(stderr, "skip %s: %s\n", entry.path().string().c_str(), error.c_str());
      fs::remove(scratch);
      ++failed;
      continue;
    }
    if (!changed) {
      fs::remove(scratch);
      continue;
    }
    fs::rename(scratch, target);
    ++written;
    vertices += changed;
  }
  // Folders made for meshes that ended up unchanged.
  for (bool removed = true; removed;) {
    removed = false;
    for (const auto& entry : fs::recursive_directory_iterator(destination))
      if (entry.is_directory() && fs::is_empty(entry.path())) {
        fs::remove(entry.path());
        removed = true;
        break;
      }
  }
  std::printf("%zu meshes read, %zu written, %zu vertex normals changed, %zu skipped\n", files,
              written, vertices, failed);
  return failed ? 1 : 0;
}
