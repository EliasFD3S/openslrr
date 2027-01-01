#pragma once

#include "slrr/paint_texture.hpp"
#include "standalone_test.hpp"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

// A single striped glyph shared by every byte. Exercise the real SCX and
// PNG paths, including mixed-case directories on a case-sensitive disk.
inline void make_font_fixture(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const auto put = [](const fs::path& path, const std::vector<uint8_t>& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    out.close();
    SLRR_REQUIRE(out);
  };

  constexpr uint32_t header = 0x38, stride = 44, vertices = 256 * 4;
  std::vector<uint8_t> mesh(8 + header + 4 + vertices * stride);
  const auto field = [&](size_t offset, auto value) {
    std::memcpy(&mesh[offset], &value, sizeof(value));
  };
  std::memcpy(mesh.data(), "INVO", 4);
  field(4, uint32_t{3});
  field(8, header);
  field(8 + header, vertices);
  for (uint32_t i = 0; i < vertices; ++i) {
    const auto offset = 8 + header + 4 + stride * i;
    const float u = i % 4 == 1 || i % 4 == 2 ? 1.f : 0.f;
    const float v = i % 4 >= 2 ? 1.f : 0.f;
    field(offset, u * 100.f);
    field(offset + 4, v * 160.f);
    field(offset + 24, u);
    field(offset + 28, v);
  }
  put(root / "FrontEnd/Meshes/FONTS/SlIi24.SCX", mesh);

  slrr::PaintImage atlas;
  atlas.width = atlas.height = 16;
  atlas.rgba.assign(16 * 16 * 4, 255);
  for (int y = 0; y < 16; ++y)
    for (int x = 0; x < 16; ++x)
      if (x % 8 < 4) atlas.rgba[(y * 16 + x) * 4 + 3] = 0;
  put(root / "FrontEnd/Textures/Fonts/SLii24.PNG", slrr::paint_png_encode(atlas));
}
