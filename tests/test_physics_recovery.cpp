#include "rpk_fixture.hpp"
#include "slrr/gameref.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/scene_instances.hpp"
#include "../src/resources/drawn_motion.hpp"
#include <cstring>
#include <limits>
#include <vector>
using namespace slrr;
const float nan_value=std::numeric_limits<float>::quiet_NaN();

struct WorldFixture:Fixture {
 Object world;
 WorldFixture(){gameref_clear();register_part_natives(vm,packs);auto* root=gameref_upsert(&world,GameRefKind::Dummy);root->empty=false;root->flags=kWorldTreeRoot;scene_instances_select(&world,nullptr,false);}
 ~WorldFixture(){scene_instances_select(nullptr,nullptr,false);scene_instances_set_resources(nullptr);gameref_clear();}
 void body(Object& object){physicsref_create_box(&object,&world,1,1,1,"fixture");gameref_set_matrix(&object,0,10,0,0,0,0);gameref_set_physics_simulated(&object,true);}
};
void matrix_rejects_nonfinite(){
 WorldFixture f;Object ref;auto* state=gameref_upsert(&ref);state->empty=false;
 gameref_set_matrix(&ref,1,2,3,.1f,.2f,.3f);
 for(int index=0;index<6;++index){float args[6]={4,5,6,.4f,.5f,.6f};args[index]=nan_value;gameref_set_matrix(&ref,args[0],args[1],args[2],args[3],args[4],args[5]);SLRR_REQUIRE(state->pos[0]==1 && state->pos[1]==2 && state->ypr[0]==.1f);}
 std::puts("PASS non-finite GameRef pose rejected atomically");
}
void malformed_free_body_does_not_stop_other_bodies(){
 WorldFixture f;Object bad,good;f.body(bad);f.body(good);
 gameref_get(&bad)->physics_size[0]=-1; // Bypass script validation: malformed engine data.
 part_physics_advance(1./60.);
 SLRR_REQUIRE(!gameref_get(&bad)->physics_simulated);
 SLRR_REQUIRE(gameref_get(&good)->pos[1]<10);
 auto y=gameref_get(&good)->pos[1];part_physics_advance(1./60.);
 SLRR_REQUIRE(gameref_get(&good)->pos[1]<y);
 std::puts("PASS malformed body disabled locally; healthy body keeps advancing");
}
void invalid_free_frame_recovers_last_pose(){
 WorldFixture f;Object bad,good;f.body(bad);f.body(good);
 part_physics_advance(1./60.);auto* state=gameref_get(&bad);float y=state->pos[1];
 std::fill(state->local_matrix,state->local_matrix+16,0.f);state->local_matrix[0]=nan_value;state->matrix_override=true;
 state->pos[0]=1; // Force the next pose update, while the matrix is corrupt.
 part_physics_advance(1./60.);
 SLRR_REQUIRE(!state->physics_simulated && !state->matrix_override);
 SLRR_REQUIRE(std::isfinite(state->pos[1]) && state->pos[1]==y);
 SLRR_REQUIRE(gameref_get(&good)->pos[1]<y);
 std::puts("PASS invalid free-body frame stays at last finite published pose");
}
struct CarFixture:WorldFixture {
 Object *good=nullptr,*bad=nullptr,*other=nullptr;
 CarFixture(){
  auto put=[](std::vector<uint8_t>& b,size_t p,uint32_t v){for(int i=0;i<4;++i)b[p+i]=uint8_t(v>>(8*i));};
  auto mesh=[&](const char* name,bool flat){
   std::vector<uint8_t> b(8+56+4+3*44+4+12,0);b[0]='I';b[1]='N';b[2]='V';b[3]='O';put(b,4,3);put(b,8,56);put(b,8+44,0xffff);
   put(b,8+56,3);float positions[9]={-100,-100,-200,100,flat?-100.f:100.f,-200,100,flat?-100.f:100.f,200};
   for(int v=0;v<3;++v)std::memcpy(b.data()+68+v*44,positions+v*3,12);
   size_t face=68+3*44;put(b,face,1);put(b,face+4,0);put(b,face+8,1);put(b,face+12,2);
   std::ofstream out(root/name,std::ios::binary);out.write((char*)b.data(),b.size());
  };mesh("good.scx",false);mesh("bad.scx",true);
  {std::ofstream cfg(root/"good.cfg");cfg<<"body 0 0 0 0 0 0 1000 box 1 1 2\nrender 0x0007\n";}
  {std::ofstream cfg(root/"bad.cfg");cfg<<"body 0 0 0 0 0 0 1000 box 1 1 2\nrender 0x0009\n";}
  const std::array<std::string,4> data={"native car good.cfg\r\n","sourcefile good.scx\r\n","native car bad.cfg\r\n","sourcefile bad.scx\r\n"};
  std::vector<uint8_t> bytes(32+4*23,0);bytes[0]='R';bytes[1]='P';bytes[2]='A';bytes[3]='K';put(bytes,4,0x200);put(bytes,16,4*23);put(bytes,20,4);
  for(size_t i=0;i<data.size();++i){size_t p=32+i*23;put(bytes,p+4,6+uint32_t(i));bytes[p+8]=i%2?14:8;put(bytes,p+14,uint32_t(bytes.size()));put(bytes,p+18,uint32_t(data[i].size()));bytes.insert(bytes.end(),data[i].begin(),data[i].end());}
  {std::ofstream out(root/"cars.rpk",std::ios::binary);out.write((char*)bytes.data(),bytes.size());}
  auto pack=packs.open_lib("cars.rpk");scene_instances_set_resources(&packs);scene_instances_select(&world,nullptr,false);
  good=part_create(vm,packs,&world,RpkIndex::make_full_id(pack,6),"good");
  bad=part_create(vm,packs,&world,RpkIndex::make_full_id(pack,8),"bad");
  SLRR_REQUIRE(good && bad);gameref_set_matrix(good,0,10,0,0,0,0);gameref_set_matrix(bad,10,10,0,0,0,0);part_command(good,"start");part_command(bad,"start");
 }
 ~CarFixture(){if(other)part_destroy(other);part_destroy(good);part_destroy(bad);scene_instances_set_resources(nullptr);}
};
void degenerate_chassis_is_suspended(){
 CarFixture f;part_physics_advance(1./60.);PartPhysicsState good,bad;
 SLRR_REQUIRE(part_physics_state(f.good,good) && good.active && good.ticks>0);
 SLRR_REQUIRE(part_physics_state(f.bad,bad) && !bad.active);
 auto ticks=good.ticks;part_physics_advance(1./60.);part_physics_state(f.good,good);SLRR_REQUIRE(good.ticks>ticks);
 std::puts("PASS degenerate chassis bounds suspended locally while a healthy chassis keeps ticking");
}
void traffic_motion_list_tracks_chassis_lifetime() {
  CarFixture f;
  part_destroy(f.bad);
  f.bad = nullptr;
  std::vector<PartMotion> cars;
  part_physics_advance(1. / 60);
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.size() == 1 && cars[0].car == f.good);

  const auto type = part_installed_tree(f.good).front().resource;
  f.other = part_create(f.vm, f.packs, &f.world, type, "second car");
  SLRR_REQUIRE(f.other);
  gameref_set_matrix(f.other, 20, 10, 0, 0, 0, 0);
  part_command(f.other, "start");
  part_physics_advance(1. / 60);
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.size() == 2 && cars[0].car != cars[1].car);
  const auto both = cars;
  // Visibility changes without rebuilding the part registry.
  gameref_get(f.good)->streamed_hidden = true;
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.size() == 1 && cars[0].car == f.other && cars[0].position[0] > 19);
  gameref_get(f.good)->streamed_hidden = false;
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.size() == 2 && cars[0].car == both[0].car && cars[1].car == both[1].car);

  part_set_external_motion(f.good, true);
  part_physics_advance(1. / 60);
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.size() == 1 && cars[0].car == f.other);
  part_destroy(f.other);
  f.other = nullptr;
  part_physical_cars(cars);
  SLRR_REQUIRE(cars.empty());
}
void lane_contacts_keep_live_id_order() {
  struct MixedCars : CarFixture {
    std::vector<Object*> added;
    ~MixedCars() {
      for (auto* car : added) part_destroy(car);
    }
  } f;
  part_destroy(f.bad);
  f.bad = nullptr;
  const auto type = part_installed_tree(f.good).front().resource;
  const auto add = [&] {
    auto* car = part_create(f.vm, f.packs, &f.world, type, "contact peer");
    SLRR_REQUIRE(car);
    f.added.push_back(car);
    return car;
  };
  // Live IDs in creation order. In one row the lane car comes first, in
  // the other the physical car does. Two intervening lane cars would hit
  // one another if they took part in the solver as a pair.
  auto* first = f.good;
  auto* lane_a = add();
  auto* lane_b = add();
  auto* left = add();
  auto* right = add();
  auto* last = add();
  const auto place = [](Object* car, float x, float z, float speed, bool lane) {
    gameref_set_matrix(car, x, 10, z, 0, 0, 0);
    const float velocity[3]{speed, 0, 0}, angular[3]{};
    part_apply_state(car, velocity, angular);
    part_command(car, "damage_multiplier 0");
    if (lane) part_set_external_motion(car, true);
  };
  place(first, 3, -20, 0, true);
  place(lane_a, 0, 0, 20, true);
  place(lane_b, 2.1f, 0, 0, true);
  place(left, 0, -20, 20, false);
  place(right, 0, 20, 20, false);
  place(last, 3, 20, 0, true);
  for (int tick = 0; tick < 8; ++tick) part_physics_advance(1. / 60);
  const auto hits = part_take_collisions();
  SLRR_REQUIRE(hits.size() == 2);
  SLRR_REQUIRE(hits[0].first == first && hits[0].second == left);
  SLRR_REQUIRE(hits[1].first == right && hits[1].second == last);
  SLRR_REQUIRE(part_take_lane_hit(first) && part_take_lane_hit(last));
  SLRR_REQUIRE(!part_take_lane_hit(lane_a) && !part_take_lane_hit(lane_b));
}
void corrupt_chassis_restores_pose(){
 CarFixture f;part_destroy(f.bad);f.bad=nullptr;part_physics_advance(1./60.);auto* node=gameref_get(f.good);
 const float y=node->local_matrix[13];node->local_matrix[0]=nan_value;node->ypr[0]=nan_value;
 part_physics_advance(1./60.);PartPhysicsState state;part_physics_state(f.good,state);
 SLRR_REQUIRE(!state.active && std::isfinite(node->local_matrix[0]) && std::isfinite(node->ypr[0]) && node->local_matrix[13]==y);
 part_physics_advance(1./60.);SLRR_REQUIRE(node->local_matrix[13]==y);
 std::puts("PASS corrupted chassis pose restored and suspended without repeated simulation");
}
void wheel_setters_reject_nonfinite_atomically(){
 CarFixture f;Object wheel,angles;wheel.fields["chassis"]=Value::make_obj(f.good);wheel.fields["wheel_id"]=Value::make_int(0);
 auto call=[&](const char* name,const char* signature,std::vector<Value> args={}){return f.registry.invoke("java.game.parts.WheelRef",name,signature,&wheel,args);};
 call("setRadius","(F)V",{Value::make_float(.4f)});call("setRadius","(F)V",{Value::make_float(nan_value)});
 SLRR_REQUIRE(call("getRadius","()F").v.f==.4f);
 angles.fields["y"]=Value::make_float(.1f);angles.fields["p"]=Value::make_float(.2f);angles.fields["r"]=Value::make_float(.3f);
 call("setYpr","(Ljava.lang.Ypr;)V",{Value::make_obj(&angles)});
 angles.fields["y"]=Value::make_float(9);angles.fields["p"]=Value::make_float(nan_value);
 call("setYpr","(Ljava.lang.Ypr;)V",{Value::make_obj(&angles)});
 auto* read=call("getYpr","()Ljava.lang.Ypr;").v.o;
 SLRR_REQUIRE(read && read->fields["y"].v.f==.1f && read->fields["p"].v.f==.2f);
 std::puts("PASS wheel scalar and vector setters reject invalid updates atomically");
}
void numerical_failure_keeps_native_pump_alive(){
 CarFixture f;part_destroy(f.bad);f.bad=nullptr;
 const auto type=part_installed_tree(f.good).front().resource;
 f.other=part_create(f.vm,f.packs,&f.world,type,"other");SLRR_REQUIRE(f.other);
 gameref_set_matrix(f.other,20,10,0,0,0,0);part_command(f.other,"start");
 part_physics_advance(1./60.);
 const float velocity[3]={std::numeric_limits<float>::max(),0,0},angular[3]={0,0,0};
 part_apply_state(f.good,velocity,angular);
 f.registry.register_method("probe.Pump","tick","()I",[](Object*,const std::vector<Value>&){
  part_physics_advance(1./60.);return Value::make_int(7); // Modal/native cleanup after pumping must remain reachable.
 });
 bool failed=false;
 for(int i=0;i<180;++i){
  SLRR_REQUIRE(f.registry.invoke("probe.Pump","tick","()I",nullptr,{}).v.i==7);
  auto* node=gameref_get(f.good);
  for(float value:node->local_matrix)SLRR_REQUIRE(std::isfinite(value));
  PartPhysicsState state;part_physics_state(f.good,state);
  if(!state.active){failed=true;break;}
 }
 SLRR_REQUIRE(failed);
 PartPhysicsState other;SLRR_REQUIRE(part_physics_state(f.other,other) && other.active && other.ticks>0);
 auto ticks=other.ticks;part_physics_advance(1./60.);part_physics_state(f.other,other);SLRR_REQUIRE(other.ticks>ticks);
 gameref_set_matrix(f.good,0,10,0,0,0,0);part_command(f.good,"start");
 part_physics_advance(1./60.);PartPhysicsState recovered;
 SLRR_REQUIRE(part_physics_state(f.good,recovered) && recovered.active && std::isfinite(recovered.height));
 std::puts("PASS numerical overflow contained; native pump and healthy chassis continue; valid placement/start retries successfully");
}
void released_car_without_driver_hits_static_wall(){
  CarFixture f;
  part_destroy(f.bad);
  f.bad=nullptr;
  Object wall;
  physicsref_create_box(&wall,&f.world,.25f,10.f,10.f,"coasting wall");
  gameref_set_matrix(&wall,5,10,0,0,0,0);
  const float velocity[3]={8,0,0},angular[3]={0,0,0};
  // setState releases a real body without assigning a Controller or AI brain.
  // configure_drive then has no torque/native driver, but must retain collision.
  part_apply_state(f.good,velocity,angular);
  SLRR_REQUIRE(part_controlled_chassis()==nullptr);
  for(int tick=0;tick<60;++tick)
    part_physics_advance(1./60.);
  const auto* node=gameref_get(f.good);
  PartPhysicsState state;
  SLRR_REQUIRE(node && part_physics_state(f.good,state) && state.active);
  std::printf("COASTING wall x=%.3f vx=%.3f ticks=%llu\n",node->pos[0],node->vel[0],static_cast<unsigned long long>(state.ticks));
  SLRR_REQUIRE(node->pos[0]>2 && node->pos[0]<4 && std::fabs(node->vel[0])<2);
  gameref_remove(&wall);
  std::puts("PASS released driverless car keeps static wall response without engine torque");
}
void malformed_dynamic_native_creation_is_transactional(){
 CarFixture f;PartConfig config;config.resource=0x12345678;config.name="invalid native test";
 PartBody body;body.shape=PartBodyShape::Box;body.box_half={1,1,1};
 body.mass=std::numeric_limits<float>::infinity();config.bodies.push_back(body);
 const auto before=gameref_get(&f.world)->children.size();
 const auto frame=part_pose_matrix({});
 SLRR_REQUIRE(part_add_dynamic_native(config,{},frame,&f.world,0)==nullptr);
 SLRR_REQUIRE(gameref_get(&f.world)->children.size()==before);
 SLRR_REQUIRE(part_add_dynamic_native(config,{},frame,&f.world,0)==nullptr);
 SLRR_REQUIRE(gameref_get(&f.world)->children.size()==before);
 std::puts("PASS invalid dynamic-native creation cleans its partial state and suppresses repeated retries");
}
struct BodyFixture : WorldFixture {
  BodyFixture() {
    register_gameref_natives(vm, packs, sections);
    register_physicsref_natives(vm);
  }
  void launch(Object& object, float x, float y, float vx, float spin = 0) {
    Object pos, velocity, angular;
    pos.fields["x"] = Value::make_float(x);
    pos.fields["y"] = Value::make_float(y);
    velocity.fields["x"] = Value::make_float(vx);
    angular.fields["y"] = Value::make_float(spin);
    registry.invoke("java.util.resource.GameRef", "setState",
        "(Ljava.lang.Vector3;Ljava.lang.Ypr;Ljava.lang.Vector3;Ljava.lang.Vector3;)V", &object,
        {Value::make_obj(&pos), Value::make_obj(nullptr),
         Value::make_obj(&velocity), Value::make_obj(&angular)});
  }
  void fix(Object& object, bool fixed) {
    registry.invoke("java.util.resource.PhysicsRef", "setStatic", "(I)V", &object,
                    {Value::make_int(fixed)});
  }
};

// #336: free bodies collide with each other; setState starts one moving.
void free_bodies_collide_and_set_state_gives_velocity(){
 BodyFixture f;Object resting,thrown;f.body(resting);f.body(thrown);
 f.launch(thrown,4,10,-12);
 auto* state=gameref_get(&thrown);
 part_physics_advance(1./60.);
 SLRR_REQUIRE(!state->state_velocity && state->pos[0]<4 && state->vel[0]<-11);
 for(int i=0;i<30;++i)part_physics_advance(1./60.);
 const auto* hit=gameref_get(&resting);
 // The thrown 1 m box stays on its side and shares its momentum.
 SLRR_REQUIRE(state->pos[0]>hit->pos[0]+.95f);
 SLRR_REQUIRE(std::fabs(state->vel[0]+hit->vel[0]+12)<.5f);
 SLRR_REQUIRE(hit->pos[0]<-1 && hit->vel[0]<-3);
 std::printf("PASS free bodies collide: thrown x %.2f, hit x %.2f vx %.2f\n",state->pos[0],hit->pos[0],hit->vel[0]);
}

void drawn_wheels_and_walkers_follow_their_own_clocks() {
  for (double direction : {-1., 1.}) {
    drawn_motion::Wheel wheel;
    physics::WheelState state, drawn;
    state.rotation = direction * 2.9;
    state.spin = direction * 300;
    state.length = .2;
    state.compliance_offset = {0, 0, .01};
    wheel.start(state, -.1);
    for (int i = 0; i < 2; ++i) {
      state.rotation = std::remainder(state.rotation + state.spin / 120, 6.283185307179586);
      wheel.step(state, 1. / 120);
    }
    state.length = .4;
    state.axle_shift = {.04, 0, 0};
    state.axle_steer = .1;
    const double angle = wheel.sample(state, .3, .5, drawn);
    SLRR_REQUIRE(std::abs(drawn.rotation - direction * 5.4) < 1e-6);
    SLRR_REQUIRE(std::abs(drawn.length - .3) < 1e-6 && std::abs(drawn.compliance_offset.x - .02) < 1e-6);
    SLRR_REQUIRE(std::abs(physics::steer_total(drawn, angle) - .15) < 1e-6);
  }
  drawn_motion::Walker walker;
  walker.advance({2, 0, 0, 3.1f}, .01f, true);
  walker.retarget(.04f);
  const drawn_motion::Walker::Point to{4, 1, 0, -3.1f};
  const auto half = walker.advance(to, .02f, false);
  SLRR_REQUIRE(half.x == 3 && half.y == .5f && std::abs(half.yaw - 3.141593f) < 1e-5f);
  SLRR_REQUIRE(walker.advance(to, 0, false).x == 3);
  walker.retarget(.02f);
  SLRR_REQUIRE(walker.advance(to, .01f, false).x == 3.5f);
  SLRR_REQUIRE(walker.advance({100, 0, 0, 0}, 0, true).x == 100);
}

void drawn_motion_tracks_only_the_last_tick() {
  BodyFixture f;
  Object box;
  f.body(box);
  f.launch(box, 0, 10, 6, 2);
  auto* state = gameref_get(&box);
  // Two whole 60 Hz ticks, followed by a frame with half a tick left.
  part_physics_advance(2. / 60);
  const float x = state->pos[0], yaw = state->ypr[0];
  const auto* previous = gameref_render_matrix(*state);
  SLRR_REQUIRE(x > .18f && yaw > .06f && previous && previous[12] > .08f && previous[12] < .11f);
  const float from = previous[12], first_yaw = std::atan2(previous[8], previous[10]);
  SLRR_REQUIRE(first_yaw > .02f && first_yaw < yaw);
  part_physics_advance(1. / 120);
  const auto* drawn = gameref_render_matrix(*state);
  SLRR_REQUIRE(drawn && std::abs(drawn[12] - .5f * (x + from)) < .0001f);
  SLRR_REQUIRE(std::abs(std::atan2(drawn[8], drawn[10]) - .5f * (yaw + first_yaw)) < .0001f);
  SLRR_REQUIRE(state->pos[0] == x && state->ypr[0] == yaw && !state->matrix_override);
  // Even an identical-pose teleport must discard the old trajectory.
  gameref_set_matrix(&box, x, state->pos[1], state->pos[2], yaw, state->ypr[1], state->ypr[2]);
  SLRR_REQUIRE(!gameref_render_matrix(*state));
  part_physics_advance(1. / 600);
  SLRR_REQUIRE(!gameref_render_matrix(*state));
}

void set_state_respects_motion_changes_between_batches() {
  BodyFixture f;
  Object box, pos;
  f.body(box);
  f.launch(box, 0, 10, 6);
  part_physics_advance(1. / 60);
  const auto* state = gameref_get(&box);
  const float x = state->pos[0], y = state->pos[1];
  SLRR_REQUIRE(x > .08f);
  // The old batch has already copied the motion. A same-pose launch must win.
  part_physics_begin(1. / 60);
  f.launch(box, x, y, -4);
  part_physics_end();
  SLRR_REQUIRE(state->pos[0] == x && state->vel[0] == -4);
  SLRR_REQUIRE(!gameref_render_matrix(*state));
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(state->pos[0] < x && state->vel[0] < -3.9f);
  f.launch(box, 99, 10, nan_value);
  SLRR_REQUIRE(state->pos[0] < x && state->vel[0] < -3.9f);
  pos.fields["x"] = Value::make_float(state->pos[0]);
  pos.fields["y"] = Value::make_float(state->pos[1]);
  physicsref_set_matrix(&box, &pos, nullptr);
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(std::fabs(state->vel[0]) < .001f);
  f.launch(box, 4, 10, 8);
  part_physics_advance(1. / 60);
  f.fix(box, true);
  f.fix(box, false);
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(std::fabs(state->vel[0]) < .001f);
  f.fix(box, true);
  f.launch(box, 7, 10, 8);
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(!state->physics_simulated && state->pos[0] == 7);
}

void generic_set_state_releases_only_dynamic_resources() {
  BodyFixture f;
  write_pack(f.root / "props.rpk", {}, {{0, 1, "native object crate.cfg\n"},
      {0, 2, "native object fixed.cfg\n"}, {0, 3, "native object mixed.cfg\n"},
      {0, 4, "native object visual.cfg\n"}, {0, 5, "native object absent.cfg\n"}});
  const char* moving = "body 0 0 0 0 0 0 50 box .5 .5 .5\n";
  const char* fixed = "body 0 0 0 0 0 0 0 box .5 .5 .5\n";
  std::ofstream(f.root / "crate.cfg") << moving;
  std::ofstream(f.root / "fixed.cfg") << fixed;
  std::ofstream(f.root / "mixed.cfg") << moving << fixed;
  std::ofstream(f.root / "visual.cfg") << moving << "nocollision\n";
  const auto pack = f.packs.open_lib("props.rpk");
  scene_instances_set_resources(&f.packs);
  scene_instances_select(&f.world, nullptr, false);
  Object parent, prop, others[6];
  gameref_set_parent(&parent, &f.world);
  gameref_set_matrix(&parent, 10, 0, 5, 1.57f, 0, 0);
  auto attach = [&](Object& object, int local, GameRefKind kind = GameRefKind::Generic) {
    auto* state = gameref_upsert(&object, kind);
    gameref_set_type(*state, RpkIndex::make_full_id(pack, local));
    gameref_set_parent(&object, &parent);
    return state;
  };
  auto* state = attach(prop, 1);
  SLRR_REQUIRE(!state->physics_simulated);
  f.launch(prop, 0, 10, 6, 2);
  SLRR_REQUIRE(state->physics_simulated && state->physics_shape == PhysicsShape::Resource);
  for (int i = 0; i < 6; ++i) {
    auto* other = attach(others[i], i < 4 ? i + 2 : 1,
                         i == 5 ? GameRefKind::RenderRef : GameRefKind::GameType);
    if (i == 4) other->trigger_shape = TriggerShape::Box;
    f.launch(others[i], 20.f + i * 5, 10, 8);
    SLRR_REQUIRE(!other->physics_simulated && other->vel[0] == 8);
  }
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(state->pos[0] > .08f && std::fabs(state->pos[2]) < .001f && state->pos[1] < 10);
  SLRR_REQUIRE(state->vel[0] > 5.9f && state->angular_vel[1] > 1.9f && state->ypr[0] > .02f);
  const auto* drawn = gameref_render_matrix(*state);
  SLRR_REQUIRE(drawn && std::abs(drawn[12]) < .0001f && std::abs(drawn[14]) < .0001f);
  SLRR_REQUIRE(gameref_simulated_bodies().size() == 1);
  gameref_set_type(*state, RpkIndex::make_full_id(pack, 2));
  SLRR_REQUIRE(!state->physics_simulated && state->physics_shape == PhysicsShape::None);
  SLRR_REQUIRE(!gameref_render_matrix(*state));
  f.launch(prop, 4, 10, 6);
  part_physics_advance(1. / 60);
  SLRR_REQUIRE(state->pos[0] == 4 && state->pos[1] == 10 && gameref_simulated_bodies().empty());
}

void lane_car_pushes_a_free_body_without_losing_its_motion() {
  CarFixture f;
  part_destroy(f.bad);
  f.bad = nullptr;
  const float lane_speed[3]{6, 0, 0}, incoming[3]{-10, 0, 0}, spin[3]{};
  part_apply_state(f.good, lane_speed, spin);
  part_set_external_motion(f.good, true);
  const auto* car = gameref_get(f.good);
  Object box;
  f.body(box);
  gameref_set_matrix(&box, 3, car->pos[1], 0, 0, 0, 0);
  part_apply_state(&box, incoming, spin);
  for (int i = 0; i < 18; ++i) part_physics_advance(1. / 60);
  const auto* pushed = gameref_get(&box);
  SLRR_REQUIRE(pushed->physics_simulated && pushed->pos[0] > 1.4f && pushed->vel[0] > 4);
  SLRR_REQUIRE(car->pos[0] == 0 && car->vel[0] == 6);
}

int main(){
 const standalone::Test tests[]={
  matrix_rejects_nonfinite,malformed_free_body_does_not_stop_other_bodies,
  invalid_free_frame_recovers_last_pose,degenerate_chassis_is_suspended,
  traffic_motion_list_tracks_chassis_lifetime,lane_contacts_keep_live_id_order,
  corrupt_chassis_restores_pose,wheel_setters_reject_nonfinite_atomically,
  numerical_failure_keeps_native_pump_alive,released_car_without_driver_hits_static_wall,
  malformed_dynamic_native_creation_is_transactional,free_bodies_collide_and_set_state_gives_velocity,
  drawn_wheels_and_walkers_follow_their_own_clocks,
  drawn_motion_tracks_only_the_last_tick,set_state_respects_motion_changes_between_batches,
  generic_set_state_releases_only_dynamic_resources,
  lane_car_pushes_a_free_body_without_losing_its_motion
 };
 return standalone::run("physics_recovery",tests);
}
