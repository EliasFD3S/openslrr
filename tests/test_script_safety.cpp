#include "save_io_fixture.hpp"
#include "slrr/script_compiler.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/gameref.hpp"
#include "slrr/script_threads.hpp"
#include "slrr/ui_time.hpp"
#include <cmath>
#include <iterator>
#include <limits>
using namespace slrr;
int main() {
  Fixture f;
  auto I=[](int32_t n){return Value::make_int(n);};
  auto F=[](float n){return Value::make_float(n);};
  Object object;
  const auto nan=F(std::numeric_limits<float>::quiet_NaN());
  SLRR_REQUIRE(native_arg_integer({},0,7)==7);
  SLRR_REQUIRE(native_arg_integer({Value::make_obj(&object)},0,7)==7);
  SLRR_REQUIRE(native_arg_integer({nan},0,7)==7);
  SLRR_REQUIRE(native_arg_integer({F(3.75f)},0)==3);
  SLRR_REQUIRE(native_arg_integer({F(1e30f)},0)==INT32_MAX);
  SLRR_REQUIRE(native_arg_object({I(1)},0)==nullptr);
  register_script_natives(f.vm,f.packs,f.sections);
  register_osd_natives(f.vm,f.packs,f.sections);
  register_lang_natives(f.vm,f.packs,f.sections);
  register_renderref_natives(f.vm,f.packs,f.sections);
  auto call=[&](const char* owner,const char* method,const char* sig,std::vector<Value> args,Object* self=nullptr){
    return f.registry.invoke(owner,method,sig,self,args);
  };
  // System.arraycopy grows the host destination, including skipped elements.
  // The destination descriptor determines the tags consumed by File.write.
  auto copy=[&](Object& src,int from,Object& dst,int to,int count){
    call("java.lang.System","arraycopy","(Ljava.lang.Object;ILjava.lang.Object;II)V",
         {Value::make_obj(&src),I(from),Value::make_obj(&dst),I(to),I(count)});
  };
  Object ints,floats,untyped;
  ints.is_array=floats.is_array=untyped.is_array=true;
  ints.class_name="[I";
  floats.class_name="[F";
  ints.slots={I(6),I(-1),I(3)};
  floats.slots={F(2.5f)};
  copy(ints,1,floats,3,2);
  SLRR_REQUIRE(floats.slots.size()==5 && floats.fields.at("length").v.i==5);
  const float copied[]{2.5f,0.f,0.f,-1.f,3.f};
  for(size_t i=0;i<std::size(copied);++i)
    SLRR_REQUIRE(floats.slots[i].tag==ValueTag::Float && floats.slots[i].v.f==copied[i]);
  copy(floats,2,floats,3,3);
  SLRR_REQUIRE(floats.slots.size()==6 && floats.fields.at("length").v.i==6);
  SLRR_REQUIRE(floats.slots[3].v.f==0.f && floats.slots[4].v.f==-1.f && floats.slots[5].v.f==3.f);
  floats.slots[1]=nan;
  floats.slots[2]=F(1e30f);
  copy(floats,0,ints,4,3);
  const int copied_ints[]{6,-1,3,0,2,0,INT32_MAX};
  SLRR_REQUIRE(ints.slots.size()==std::size(copied_ints));
  for(size_t i=0;i<ints.slots.size();++i)
    SLRR_REQUIRE(ints.slots[i].tag==ValueTag::Int && ints.slots[i].v.i==copied_ints[i]);
  copy(ints,0,untyped,1,1);
  copy(ints,0,untyped,INT32_MAX,1);
  copy(ints,INT32_MAX,untyped,0,1);
  call("java.lang.System","arraycopy","(Ljava.lang.Object;ILjava.lang.Object;II)V",
       {Value::make_obj(&ints),nan,Value::make_obj(&untyped),I(0),I(1)});
  SLRR_REQUIRE(untyped.slots.size()==2 && untyped.fields.at("length").v.i==2);
  SLRR_REQUIRE(untyped.slots[0].tag==ValueTag::Obj && untyped.slots[0].v.o==nullptr);
  SLRR_REQUIRE(untyped.slots[1].tag==ValueTag::Int && untyped.slots[1].v.i==6);
  Object refs,second,third;
  refs.is_array=true;
  refs.class_name="[Ljava.lang.Object;";
  refs.slots={Value::make_obj(&object),Value::make_obj(&second),Value::make_obj(&third)};
  copy(refs,0,refs,1,3);
  copy(refs,1,refs,0,3);
  copy(refs,0,refs,5,1);
  const Object* identities[]{&object,&second,&third,&third,nullptr,&object};
  SLRR_REQUIRE(refs.slots.size()==std::size(identities) && refs.fields.at("length").v.i==6);
  for(size_t i=0;i<refs.slots.size();++i)
    SLRR_REQUIRE(refs.slots[i].tag==ValueTag::Obj && refs.slots[i].v.o==identities[i]);
  SLRR_REQUIRE(call("java.game.OptionsDialog","getRendererOption","(I)I",{}).v.i==0);
  auto& graphics=host_enhanced_graphics();const int previous=graphics.msaa;
  call("java.game.OptionsDialog","setRendererOption","(II)V",{});
  SLRR_REQUIRE(graphics.msaa==previous);
  call("java.game.OptionsDialog","setRendererOption","(II)V",{F(0),F(2)});
  SLRR_REQUIRE(graphics.msaa==2);graphics.msaa=previous;
  for (auto args : {std::vector<Value>{},std::vector<Value>{I(1)},std::vector<Value>{Value::make_obj(&object),nan,I(32)}})
    call("java.render.GfxEngine","changeVideoMode","(III)V",args);
  call("java.game.OptionsDialog","setRendererOption","(II)V",{I(0),Value::make_obj(&object)});
  SLRR_REQUIRE(graphics.msaa==previous);
  Object text,font;
  slrr_text_create(&text,&font,0,0);slrr_text_set_string(&text,"test");
  slrr_text_update(&text);
  call("java.render.Text","setPos","(FF)V",{I(1),F(.5f)},&text);
  SLRR_REQUIRE(slrr_osd_texts().back().x==1.f && slrr_osd_texts().back().y==.5f);
  slrr_text_destroy(&text);
  Object render,position,orientation;
  gameref_upsert(&render,GameRefKind::RenderRef);
  position.fields["x"]=I(2);position.fields["y"]=F(3);position.fields["z"]=I(4);
  orientation.fields["y"]=I(1);
  call("java.util.resource.RenderRef","setMatrix","(Ljava.lang.Vector3;Ljava.lang.Ypr;)V",
       {Value::make_obj(&position),Value::make_obj(&orientation)},&render);
  const auto* state=gameref_get(&render);
  SLRR_REQUIRE(state && state->pos[0]==2 && state->pos[1]==3 && state->pos[2]==4);
  gameref_remove(&render);
  Object camera;
  call("java.render.Camera","create","(Ljava.util.resource.ResourceRef;Ljava.render.Viewport;IFFFFFII)V",{Value::make_obj(nullptr),Value::make_obj(nullptr),F(3)},&camera);
  SLRR_REQUIRE(gameref_get(&camera)->cam_pri==3);
  call("java.render.Camera","activate","(Ljava.render.Viewport;I)V",{Value::make_obj(nullptr),F(5)},&camera);
  SLRR_REQUIRE(gameref_get(&camera)->cam_pri==5);
  call("java.render.Camera","destroy","()V",{},&camera);
  auto time=call("java.lang.String","timeToString","(FI)Ljava.lang.String;",{I(79),F(2)});
  SLRR_REQUIRE(time.tag==ValueTag::Obj && time.v.o->str==format_game_time(79,2));
  // Float.toString formats each float conversion as the exe's sprintf (#748).
  auto ftos=[&](float v,const char* fmt){
    auto r=call("java.lang.Float","toString","(FLjava.lang.String;)Ljava.lang.String;",{F(v),Value::make_obj(f.vm.new_string(fmt))});
    return r.tag==ValueTag::Obj&&r.v.o?r.v.o->str:std::string("<null>");
  };
  SLRR_REQUIRE(ftos(2.5f,"%1.0f mm")=="2 mm");
  SLRR_REQUIRE(ftos(12.25f,"   %1.1f deg")=="   12.2 deg"||ftos(12.25f,"   %1.1f deg")=="   12.3 deg");
  SLRR_REQUIRE(ftos(50.f,"%1.0f%%")=="50%");
  SLRR_REQUIRE(ftos(3.5f,"%6.2f|%-6.1f|%+.1f")=="  3.50|3.5   |+3.5");
  SLRR_REQUIRE(ftos(1500.f,"%g")=="1500" && ftos(1500.f,"%.2e")=="1.50e+03");
  SLRR_REQUIRE(ftos(1.f,"%d %s (% of)")=="  (f)"); // a non-float conversion letter is dropped
  SLRR_REQUIRE(ftos(1.f,"%999f")=="f"); // a width past two digits is refused
  time=call("java.lang.String","timeToString","(F)Ljava.lang.String;",{Value::make_obj(&object)});
  SLRR_REQUIRE(time.v.o->str==format_game_time(0,0));
  call("java.lang.System","exit","(Ljava.lang.String;)V",{I(1)});
  SLRR_REQUIRE(f.vm.get_static("java.lang.System","_hostQuit").v.i==1);
  // Math natives: radians, no NaN or infinity reaches the script.
  auto math=[&](const char* method,std::vector<Value> args){
    return call("java.lang.Math",method,std::string(method)=="atan2"?"(FF)F":"(F)F",args).v.f;
  };
  auto close_to=[](float a,float b){return std::fabs(a-b)<1e-5f;};
  SLRR_REQUIRE(close_to(math("sin",{F(1.5707964f)}),1.f) && close_to(math("cos",{I(0)}),1.f));
  SLRR_REQUIRE(close_to(math("tan",{F(0.7853982f)}),1.f) && close_to(math("atan",{I(1)}),0.7853982f));
  SLRR_REQUIRE(close_to(math("asin",{F(2.f)}),1.5707964f) && close_to(math("acos",{F(-5.f)}),3.1415927f));
  SLRR_REQUIRE(close_to(math("atan2",{I(1),I(-1)}),2.3561945f) && math("atan2",{})==0.f);
  SLRR_REQUIRE(close_to(math("exp",{I(1)}),2.7182817f) && math("exp",{F(1000.f)})==0.f);
  SLRR_REQUIRE(close_to(math("log",{F(2.7182817f)}),1.f) && math("log",{I(0)})==0.f && math("log",{F(-1.f)})==0.f);
  SLRR_REQUIRE(close_to(math("wrapAngle",{F(4.f)}),4.f-6.2831853f) && close_to(math("wrapAngle",{F(-7.f)}),-7.f+6.2831853f));
  SLRR_REQUIRE(std::isfinite(math("wrapAngle",{F(1e30f)})) && math("sin",{nan})==0.f);
  fs::create_directories(f.root/"probe/src");
  std::ofstream(f.root/"probe/src/Safety.java") << R"JAVA(package probe;
public class Safety {
 public static void store(int[] a,int i,int v){a[i]=v;}
 public static void compound(int[] a,int i,int v){a[i]+=v;}
 public static int[] fees(float price){
   int[] a;
   a=new int[1];
   a[0]=price;
   a[0]+=1.5;
   return a;
 }
 public static float[] ratios(){
   float[] a;
   a=new float[4];
   a[1]=1;
   a[2]=2.5;
   a[3]+=2;
   a[6]=-1;
   return a;
 }
}
)JAVA";
  auto report=script_compile_all(f.root.string(),"probe");
  SLRR_REQUIRE(report.failed==0 && report.succeeded>0);
  fs::path compiled;
  for(auto& entry:fs::recursive_directory_iterator(f.root))if(entry.path().extension()==".class")compiled=entry.path();
  SLRR_REQUIRE(!compiled.empty() && f.vm.load_class_file(compiled.string()));
  Object array;array.is_array=true;array.slots={I(1)};array.fields["length"]=I(1);
  auto store=[&](const char* method,int index,int value){f.vm.invoke("probe.Safety",method,"([III)V",{Value::make_obj(&array),I(index),I(value)},true);};
  store("store",3,9);SLRR_REQUIRE(array.slots.size()==4 && array.slots[3].v.i==9 && array.fields["length"].v.i==4);
  store("compound",3,2);SLRR_REQUIRE(array.slots[3].v.i==11);
  for(int index:{-1,1<<20,INT32_MAX}) {
    store("store",index,99);store("compound",index,99);
    SLRR_REQUIRE(array.slots.size()==4 && array.fields["length"].v.i==4 && array.slots[3].v.i==11);
  }
  // A float[] stays typed when the expression assigned to it is integral.
  // File.write chooses its overload from the value it gets from the array.
  const auto ratios=f.vm.invoke("probe.Safety","ratios","()[F",{},true);
  SLRR_REQUIRE(ratios.tag==ValueTag::Obj && ratios.v.o && ratios.v.o->is_array);
  const auto &slots=ratios.v.o->slots;
  const float expected[]{0.f,1.f,2.5f,2.f,0.f,0.f,-1.f};
  SLRR_REQUIRE(slots.size()==std::size(expected));
  for(size_t i=0;i<slots.size();++i)
    SLRR_REQUIRE(slots[i].tag==ValueTag::Float && slots[i].v.f==expected[i]);
  const auto fees=f.vm.invoke("probe.Safety","fees","(F)[I",{F(3.9f)},true);
  SLRR_REQUIRE(fees.tag==ValueTag::Obj && fees.v.o && fees.v.o->slots.size()==1);
  SLRR_REQUIRE(fees.v.o->slots[0].tag==ValueTag::Int && fees.v.o->slots[0].v.i==4);
  // The patched Math class: its constants and script helpers, read from a
  // caller compiled against it.
  const fs::path math_class=fs::path("patch/system/Scripts/lang/Math.class");
  fs::create_directories(f.root/"system/Scripts/lang");
  fs::copy_file(math_class,f.root/"system/Scripts/lang/Math.class");
  SLRR_REQUIRE(f.vm.load_class_file((f.root/"system/Scripts/lang/Math.class").string()));
  fs::create_directories(f.root/"probe2/src");
  std::ofstream(f.root/"probe2/src/MathUse.java") << R"JAVA(package probe2;
public class MathUse {
 public static float pi(){return Math.PI;}
 public static float rad(float d){return d*Math.DEG2RAD;}
 public static float clamp(float v){return Math.clamp(v,-1.0,2.0);}
 public static float mix(float t){return Math.lerp(10.0,20.0,t);}
 public static float absmin(float a,float b){return Math.min(Math.abs(a),Math.abs(b));}
 public static float wave(float a){return Math.sin(a)+Math.max(Math.sign(a),0.0);}
 public static int pick(int n){return Math.randomInt(n);}
 public static void seed(int n){Math.setrandseed(n);}
 public static void reset(){Math.randomize();}
 public static float draw(){return Math.random();}
 public static float workerDraw;
 public void run(){workerDraw=Math.random();}
}
)JAVA";
  report=script_compile_all(f.root.string(),"probe2");
  SLRR_REQUIRE(report.failed==0 && report.succeeded>0);
  SLRR_REQUIRE(f.vm.load_class_file((f.root/"probe2/MathUse.class").string()));
  auto use=[&](const char* method,const char* sig,std::vector<Value> args){return f.vm.invoke("probe2.MathUse",method,sig,args,true);};
  auto as_float=[](Value v){return v.tag==ValueTag::Int?float(v.v.i):v.v.f;};
  SLRR_REQUIRE(close_to(as_float(use("pi","()F",{})),3.1415927f));
  SLRR_REQUIRE(close_to(as_float(use("rad","(F)F",{F(180.f)})),3.1415927f));
  SLRR_REQUIRE(as_float(use("clamp","(F)F",{F(5.f)}))==2.f && as_float(use("clamp","(F)F",{F(-5.f)}))==-1.f && as_float(use("clamp","(F)F",{F(.5f)}))==.5f);
  SLRR_REQUIRE(close_to(as_float(use("mix","(F)F",{F(.25f)})),12.5f));
  SLRR_REQUIRE(as_float(use("absmin","(FF)F",{F(-3.f),F(2.f)}))==2.f);
  SLRR_REQUIRE(close_to(as_float(use("wave","(F)F",{F(1.5707964f)})),2.f) && close_to(as_float(use("wave","(F)F",{F(-1.5707964f)})),-1.f));
  for(int i=0;i<50;++i){const int r=use("pick","(I)I",{I(3)}).v.i;SLRR_REQUIRE(r>=0 && r<3);}
  SLRR_REQUIRE(use("pick","(I)I",{I(0)}).v.i==0);
  // The same Windows sequence must span the host and a script fiber.
  // The Windows CRT gives a new fiber its own default seed.
  const auto old_seed=natives_random_seed();
  natives_fix_random_seed(42);
  auto draw=[&]{return as_float(use("draw","()F",{}));};
  use("reset","()V",{});
  SLRR_REQUIRE(draw()==175.f/32768.f);
  auto* worker=f.vm.new_object("probe2.MathUse");
  script_thread_start(f.vm,worker);
  for(int i=0;i<10 && script_thread_alive(f.vm,worker);++i) script_threads_tick(f.vm);
  SLRR_REQUIRE(!script_thread_alive(f.vm,worker));
  script_threads_shutdown(f.vm);
  SLRR_REQUIRE(as_float(f.vm.get_static("probe2.MathUse","workerDraw"))==400.f/32768.f);
  {
    Fixture other;
    register_lang_natives(other.vm,other.packs,other.sections);
    SLRR_REQUIRE(other.registry.invoke("java.lang.Math","random","()F",nullptr,{}).v.f==175.f/32768.f);
  }
  SLRR_REQUIRE(draw()==17869.f/32768.f);
  use("seed","(I)V",{I(-1)});
  SLRR_REQUIRE(draw()==35.f/32768.f);
  use("seed","(I)V",{I(30091)});
  SLRR_REQUIRE(draw()==32767.f/32768.f);
  use("reset","()V",{});
  SLRR_REQUIRE(draw()==175.f/32768.f);
  natives_fix_random_seed(old_seed);
  store("store",(1<<20)-1,7);
  SLRR_REQUIRE(array.slots.size()==(1<<20) && array.slots.back().v.i==7);
  std::puts("PASS native short/mistagged/boxed arguments; bounded direct and compound array stores");
}
