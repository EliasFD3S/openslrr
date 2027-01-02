// Render through the shipping font loader, text batching and shaders.
#include "save_io_fixture.hpp"
#include "slrr/scene_presentation.hpp"
#include "../src/render/bgfx_lib_backend.hpp"
#include "font_fixture.hpp"
#include <cstdlib>
#include <string_view>
using namespace slrr;
int main(int argc,char** argv) {
  std::setvbuf(stdout,nullptr,_IONBF,0);
  Fixture f;
  const bool synthetic = argc > 1 && std::string_view(argv[1]) == "--synthetic";
  if (synthetic) make_font_fixture(f.root);
  LibBgfxBackend backend;
  try {
    osd_clear_widgets();slrr_text_clear_all();
    OsdWidget sentinel; sentinel.hidden=true; osd_add_widget(sentinel); // Same touched OSD views in empty/full frames.
    const char* font_root = std::getenv("SLRR_GAME_ROOT");
    slrr_font_set_game_root(synthetic ? f.root.string() : fs::absolute(font_root ? font_root : "data/game").string());
    Object font;
    SLRR_REQUIRE(slrr_font_load(&font,"slii24"));
    SLRR_REQUIRE(backend.open(1280,800,"OSD text batch regression"));
    backend.set_osd_overlay(true);
    backend.set_garage_viewport(true,0); // Keep the normal presentation gate open.
#ifdef _WIN32
    SetWindowPos(static_cast<HWND>(backend.native_hwnd()),nullptr,-32000,-32000,0,0,
                 SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
#endif
    auto settle = [&]() {
      for (int i=0; i<8; ++i) {
        backend.pump(0);
        backend.flush();
#ifdef _WIN32
        ShowWindow(static_cast<HWND>(backend.native_hwnd()), SW_HIDE);
#endif
      }
      return bgfx::getStats()->numDraw;
    };
    std::printf("ready=%d overlay=%d transition=%d\n",backend.ready(),backend.osd_draw_enabled(),scene_transition_blocks_presentation());
    const auto empty=settle();
    if (synthetic) {
      SLRR_REQUIRE(backend.request_screenshot((f.root/"empty.tga").string()));
      settle();
    }
    std::vector<Object> lines(20);
    Object owners[3], viewports[3];
    for(int i=0;i<3;++i){viewports[i].fields["pri"]=Value::make_int(i);owners[i].fields["vp"]=Value::make_obj(&viewports[i]);}
    for(int i=0;i<20;++i) {
      slrr_text_create(&lines[i],&font,-.95f,-.95f+i*.09f);
      slrr_text_set_string(&lines[i],std::string(50,'A').c_str());
      slrr_text_set_color(&lines[i],i%2?0x80ffd040u:0xff60a0ffu);
      slrr_text_set_osd(&lines[i],&owners[i%3]);
      SlrrFontEffects effects;
      effects.outline_px = i%2 ? 1.5f : 0.f;
      effects.shadow_x = effects.shadow_y = i%4 >= 2 ? 2.f : 0.f;
      effects.shadow_color = i%4 >= 2 ? 0xc0000000u : 0u;
      slrr_text_set_effects(&lines[i], effects);
      slrr_text_update(&lines[i]);
    }
    std::printf("registered=%zu font=%d ready=%d\n",slrr_osd_texts().size(),slrr_font_ready(&font),backend.ready());
    const auto full=settle();
    const auto path=synthetic ? f.root/"text.tga" : fs::path(argv[0]).replace_extension(".tga");
    SLRR_REQUIRE(backend.request_screenshot(fs::absolute(path).string()));settle();
    for(auto& line:lines)slrr_text_destroy(&line);
    const auto hidden=settle();
    if (synthetic) {
      SLRR_REQUIRE(backend.request_screenshot((f.root/"hidden.tga").string()));
      settle();
    }
    backend.close();
    slrr_font_forget(&font);
    if (synthetic) {
      const auto bytes = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        SLRR_REQUIRE(in);
        return std::vector<char>(std::istreambuf_iterator<char>(in), {});
      };
      auto before = bytes(f.root/"empty.tga");
      auto text = bytes(path);
      auto after = bytes(f.root/"hidden.tga");
      SLRR_REQUIRE(before.size() > 18 && before.size() == text.size() && before == after);
      size_t changed = 0;
      for (size_t i = 18; i + 3 < text.size(); i += 4)
        if (before[i] != text[i] || before[i+1] != text[i+1] || before[i+2] != text[i+2])
          ++changed;
      std::printf("text pixels changed=%zu\n", changed);
      SLRR_REQUIRE(changed > 1000);
    }
    std::printf("GPU text: 20 lines / 1000 glyphs; empty=%u full=%u hidden=%u text_draws=%u\n",empty,full,hidden,full-empty);
    SLRR_REQUIRE(full>=empty&&full-empty==20&&hidden==empty);
    return 0;
  } catch(const std::exception& e) {std::fprintf(stderr,"osd_text_gpu: %s\n",e.what());if(backend.ready())backend.close();return 1;}
}
