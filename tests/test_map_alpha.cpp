#include "save_io_fixture.hpp"
#include "slrr/scx_mesh.hpp"
#include "slrr/legacy_neon.hpp"
#include <string_view>
using namespace slrr;
void cutout_assets() {
 for(const char* path:{"game/objects/meshes/roadtest26_egyedi/roadtest26_egyedi.scx",
     "game/objects/meshes/area_200_egyedi/area_200_egyedi.scx",
     "game/objects/meshes/area_19_egyedi/area_19_egyedi.scx"}) {
  const auto mesh=load_scx_geometry(path);
  SLRR_REQUIRE(mesh.info.ok && mesh.info.version==4);
  size_t count=0;
  for(const auto& group:mesh.groups) {
   if(!(group.material_flags & 0x20000000u))continue;
   const auto surface=scx_surface(mesh.info.version,group);
   SLRR_REQUIRE(surface.cutout && !surface.blend && !surface.color_mix);
   if(group.material_type==3)++count;
  }
  SLRR_REQUIRE(count>0);
  std::printf("PASS %s: %zu ColorMixTex sections retain authored alpha holes\n",path,count);
 }
}
void dealer_rail_alpha() {
 const auto mesh=load_scx_geometry("game/misc/dealer/meshes/marketkulso.scx");
 SLRR_REQUIRE(mesh.info.ok && mesh.info.version==4);
 bool rail=false;
 for(const auto& group:mesh.groups) {
  if(group.name!="korlat")continue;
  SLRR_REQUIRE(group.material_type==0 && (group.material_flags & 0x40000000u));
  const auto surface=scx_surface(mesh.info.version,group);
  SLRR_REQUIRE(surface.blend && !surface.cutout && !surface.color_mix);rail=true;
 }
 SLRR_REQUIRE(rail);
 std::puts("PASS actual dealer type-0 rail uses texture alpha without a glass colour function");
}
void opaque_paint_and_legacy() {
 ScxGroup group;group.material_type=3;group.material_flags=0x80000000u;
 auto surface=scx_surface(4,group);
 SLRR_REQUIRE(surface.color_mix && !surface.cutout && !surface.blend);
 for(uint32_t kind:{0u,3u,4u,7u,0x33u}) {
  group.material_type=kind;group.material_flags=0xa0000000u;surface=scx_surface(4,group);
  SLRR_REQUIRE(surface.cutout && !surface.blend && !surface.color_mix);
  group.material_flags=0xc0000000u;surface=scx_surface(4,group);
  SLRR_REQUIRE(surface.blend && !surface.cutout && !surface.color_mix);
 }
 group.material_flags=1;surface=scx_surface(3,group);
 SLRR_REQUIRE(surface.cutout && !surface.blend);
 group.material_flags=0x101;surface=scx_surface(3,group);
 SLRR_REQUIRE(surface.blend && !surface.cutout);
 group.material_flags=0x100;surface=scx_surface(3,group);
 SLRR_REQUIRE(!surface.blend && !surface.cutout && !surface.color_mix);
 std::puts("PASS opaque paint and legacy SCX3 cutout/blended/vertex-paint contracts");
}
void storefront_material_opacity(){
 size_t plain=0,textured=0;
 for(const char* path:{"game/objects/meshes/12x6_uveges/12x6_uveges_uveg.scx",
     "game/objects/meshes/12x6_uveges_uveg/12x6_uveges_uveg.scx",
     "game/objects/meshes/15x9_shop/15x9_shop_uveg.scx",
     "game/objects/meshes/23x5_shop/23x5_shop_uveg.scx",
     "game/objects/meshes/06x5_shop_uveg/06x5_shop_uveg.scx"}){
  auto mesh=load_scx_geometry(path);SLRR_REQUIRE(mesh.info.ok && mesh.info.version==4);
  for(const auto& group:mesh.groups){
   SLRR_REQUIRE(scx_surface(4,group).blend);
   float tint[4]={1.f,1.f,1.f,1.f};scx_modulate_blend(4,group,tint);
   SLRR_REQUIRE(tint[3]==group.diffuse[3] && tint[3]>.2f && tint[3]<.51f);
   if(group.texture_index==0xffff){
    ++plain;for(int i=0;i<3;++i)SLRR_REQUIRE(tint[i]==group.diffuse[i] && tint[i]<1.f);
   }else{
    ++textured;for(int i=0;i<3;++i)SLRR_REQUIRE(tint[i]==1.f);
   }
  }
 }
 SLRR_REQUIRE(plain==2 && textured==3);
 ScxGroup image;image.material_flags=0xc0000000u;image.texture_index=0;
 image.diffuse[3]=.5f;
 float premult[4]={1.f,1.f,1.f,1.f};scx_modulate_blend(4,image,premult,true);
 SLRR_REQUIRE(premult[0]==.5f && premult[1]==.5f && premult[2]==.5f && premult[3]==.5f);
 ScxGroup opaque;opaque.diffuse[3]=0.25f;
 float tint[4]={.5f,.6f,.7f,.8f};scx_modulate_blend(4,opaque,tint);
 SLRR_REQUIRE(tint[0]==.5f && tint[3]==.8f);
 opaque.material_flags=0x101;scx_modulate_blend(3,opaque,tint);
 SLRR_REQUIRE(tint[0]==.5f && tint[3]==.8f);
 std::puts("PASS 5 real storefront glasses: material opacity, untextured tint and black-diffuse textured RGB; opaque/legacy unchanged");
}
// #330: the ROC garage stuff is a script RenderRef, drawn with the legacy
// cutout. Its tent canvas is ColorMixTex (type 7, no coverage flag) with
// texture alpha 0.13-0.33, so the half-alpha cutout dropped the canvas.
void roc_tent_canvas_is_not_cut(){
 const auto mesh=load_scx_geometry("game/misc/garage/g4/roc_g_egyeb.SCX");
 SLRR_REQUIRE(mesh.info.ok && mesh.info.version==4);
 size_t canvas=0,plain=0;
 for(const auto& group:mesh.groups){
  const auto surface=scx_surface(4,group);
  if(group.name=="satorteto"){
   SLRR_REQUIRE(group.material_type==7 && surface.color_mix && !surface.blend && !surface.cutout);
   SLRR_REQUIRE(scx_color_mix_function(group.material_type));
   SLRR_REQUIRE(!scx_legacy_cutout(4,&group,group.material_flags));++canvas;
  }else if(group.material_type==0 && !surface.blend && !surface.cutout){
   // Plain Tex sections such as the tabmatte1_alphas brace keep the cutout.
   SLRR_REQUIRE(scx_legacy_cutout(4,&group,group.material_flags));++plain;
  }
 }
 SLRR_REQUIRE(canvas==1 && plain>0);
 // The map tent object has the same canvas section.
 const auto object=load_scx_geometry("game/objects/meshes/sator/sator.scx");
 bool found=false;
 for(const auto& group:object.groups)
  if(group.name=="satorteto"){SLRR_REQUIRE(group.material_type==7 && !scx_surface(4,group).cutout);found=true;}
 SLRR_REQUIRE(found);
 ScxGroup flagged;flagged.material_type=7;flagged.material_flags=0xa0000000u;
 SLRR_REQUIRE(scx_legacy_cutout(4,&flagged,flagged.material_flags));
 SLRR_REQUIRE(scx_legacy_cutout(4,nullptr,0) && !scx_legacy_cutout(3,nullptr,0) && scx_legacy_cutout(3,nullptr,1));
 for(uint32_t kind:{0x03u,0x07u,0x0bu,0x0fu,0x13u,0x17u,0x1bu,0x1fu,0x23u,0x27u})SLRR_REQUIRE(scx_color_mix_function(kind));
 for(uint32_t kind:{0x00u,0x04u,0x0cu,0x30u,0x31u,0x33u})SLRR_REQUIRE(!scx_color_mix_function(kind));
 std::printf("PASS ROC tent canvas (ColorMixTex) is not cut; %zu plain Tex sections keep the legacy cutout\n",plain);
}
void room_fixture_geometry() {
  using Fitting = ScxGeometry::Fitting;
  auto dealer = load_scx_geometry("game/misc/dealer/meshes/marketkulso.scx");
  SLRR_REQUIRE(dealer.info.ok);
  dealer.textures.resize(26);
  dealer.textures[23] = "misc/dealer/textures/plafonlampa.dds";
  const size_t indices = dealer.indices.size();
  adapt_legacy_neon_fixtures(dealer);
  SLRR_REQUIRE(dealer.fitting == Fitting::Recessed && dealer.ceiling_light_anchors.size() == 15);
  SLRR_REQUIRE(dealer.indices.size() == indices);
  size_t lower = 0, upper = 0, lit = 0;
  for (const auto& p : dealer.ceiling_light_anchors) {
    if (std::abs(p[1] - 4.292f) < .005f) ++lower;
    if (std::abs(p[1] - 5.592f) < .005f) ++upper;
  }
  for (const auto& group : dealer.groups) if (group.self_illuminated) {
    SLRR_REQUIRE(group.name == "spot");
    ++lit;
  }
  SLRR_REQUIRE(lower == 6 && upper == 9 && lit == 1);
  auto bay = load_scx_geometry("game/misc/garage/g4/roc_g_egyeb.SCX");
  SLRR_REQUIRE(bay.info.ok);
  bay.textures.resize(30);
  bay.textures[28] = "maps/textures/satortetoanyag.dds";
  adapt_legacy_neon_fixtures(bay);
  SLRR_REQUIRE(bay.fitting == Fitting::Canopy && bay.ceiling_light_anchors.size() == 4);
  for (const auto& p : bay.ceiling_light_anchors) {
    SLRR_REQUIRE(std::abs(std::abs(p[0]) - 1.37f) < .02f && std::abs(p[1] - 1.836f) < .01f);
    SLRR_REQUIRE(std::abs(std::abs(p[2]) - 1.56f) < .02f);
  }
  for (const auto& group : bay.groups) SLRR_REQUIRE(!group.self_illuminated);
  auto tent = load_scx_geometry("game/objects/meshes/sator/sator.scx");
  SLRR_REQUIRE(tent.info.ok);
  tent.textures = {"", bay.textures[28]};
  adapt_legacy_neon_fixtures(tent);
  SLRR_REQUIRE(tent.ceiling_light_anchors.empty());
  std::puts("PASS 15 dealer fittings, four service lights and no lamps on single tents");
}
int main(int argc, char **argv) {
  if (argc > 1 && std::string_view(argv[1]) == "--synthetic") {
    const standalone::Test tests[] = {opaque_paint_and_legacy};
    return standalone::run("map_alpha", tests);
  }
  const standalone::Test tests[] = {cutout_assets, dealer_rail_alpha, opaque_paint_and_legacy,
                                    storefront_material_opacity, roc_tent_canvas_is_not_cut,
                                    room_fixture_geometry};
  return standalone::run("map_alpha", tests);
}
