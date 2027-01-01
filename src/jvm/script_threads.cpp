#include "slrr/script_threads.hpp"
#include "slrr/jvm.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/host_clock.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <memory>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <boost/context/fiber.hpp>
#include <boost/context/protected_fixedsize_stack.hpp>
#endif
namespace slrr {
namespace {
using Clock=std::chrono::steady_clock;
// Wake times use the simulation's clock (#772).
double now(){return host_clock_seconds();}
// A frame-locked benchmark (#772) measures slices and the frame's script
// budget in checkpoints (one every 2048 interpreter steps) instead of
// milliseconds, so a thread yields at the same instruction in every run.
constexpr int kCheckpointsPerMs=8;
struct Cancelled {};
struct Scheduler;
struct Thread {
  Scheduler* scheduler=nullptr; Object* object=nullptr;
#ifdef _WIN32
  void* fiber=nullptr;
#else
  // Each suspended stack owns its continuation back to the host. A resume
  // transfers that ownership, without moving any VM work to another thread.
  boost::context::fiber fiber, host;
#endif
  bool alive=false, suspended=false, stopping=false;
  double wake=0; Jvm::ExecutionState execution;
  uint64_t order=0;  // start order: ties run in it, not by address (#772)
};
struct Scheduler {
  Jvm* vm=nullptr;
#ifdef _WIN32
  void* host=nullptr;
  bool converted=false;
#endif
  bool ticking=false, shutting_down=false;
  Thread* current=nullptr;Clock::time_point deadline;
  int slice_checkpoints=0, slice_budget=0;  // frame-locked slices (#772)
  size_t next=0;uint64_t started=0;
  Jvm::ExecutionState host_execution;
  std::unordered_map<Object*,std::unique_ptr<Thread>> threads;
};
std::unordered_map<Jvm*,std::unique_ptr<Scheduler>> schedulers;
Scheduler& state(Jvm& vm){auto& p=schedulers[&vm];if(!p){p=std::make_unique<Scheduler>();p->vm=&vm;}return *p;}
Thread* find(Jvm& vm,Object* o){auto s=schedulers.find(&vm);if(s==schedulers.end())return nullptr;auto i=s->second->threads.find(o);return i==s->second->threads.end()?nullptr:i->second.get();}
void restore_host(Scheduler& s, Thread& t) {
  s.vm->exchange_execution_state(t.execution);
  s.vm->exchange_execution_state(s.host_execution);
}
void yield(Scheduler& s){
  auto& t=*s.current;
  restore_host(s, t);
#ifdef _WIN32
  SwitchToFiber(s.host);
#else
  t.host = std::move(t.host).resume();
#endif
  if(t.stopping)throw Cancelled{};
}
void run(Thread& t){
  auto& s=*t.scheduler;
  try {
    if(t.stopping)throw Cancelled{};
    Object* target=t.object;
    auto i=target->fields.find("target");
    if(i!=target->fields.end()&&i->second.tag==ValueTag::Obj&&i->second.v.o)target=i->second.v.o;
    s.vm->invoke_by_name(target->class_name,"run",{Value::make_obj(target)},false);
  } catch(const Cancelled&) {} catch(const std::exception& e){std::fprintf(stderr,"[thread] %s\n",e.what());}
  t.alive=false;t.object->fields["_thread_alive"]=Value::make_int(0);
  restore_host(s, t);
}
#ifdef _WIN32
void WINAPI entry(void* p){
  auto& t=*static_cast<Thread*>(p);
  run(t);
  SwitchToFiber(t.scheduler->host);
  std::terminate();
}
#endif
void resume(Scheduler& s,Thread& t){
  // MAX_PRIORITY is used by script loaders. Give CPU-bound loading a
  // bounded frame-sized burst instead of spreading it over dozens of frames.
  const int priority=std::max(0,script_thread_priority(t.object));
  const int slice=1+(priority*15)/10;
  s.current=&t;s.deadline=Clock::now()+std::chrono::milliseconds(slice);
  s.slice_checkpoints=s.slice_budget=slice*kCheckpointsPerMs;
  s.vm->exchange_execution_state(s.host_execution);
  s.vm->exchange_execution_state(t.execution);
  const auto started=Clock::now();
#ifdef _WIN32
  SwitchToFiber(t.fiber);
#else
  t.fiber = std::move(t.fiber).resume();
#endif
  s.current=nullptr;
  // Slice use (#670): a MAX_PRIORITY loader may hold the frame for 16 ms.
  static auto& t_run=dbg::stat("Scripts/Threads/Run time",dbg::Kind::Time);
  static auto& t_loader=dbg::stat("Scripts/Threads/Run time/MAX_PRIORITY loaders",dbg::Kind::Time,{},
                                  "Threads at priority 10: up to a 16 ms slice per frame");
  const double ran=std::chrono::duration<double,std::milli>(Clock::now()-started).count();
  t_run.add(ran);
  if(priority>=10)t_loader.add(ran);
  // SLRR_THREAD_STATS=1 names the threads whose slice took over 2 ms.
  static const bool log=std::getenv("SLRR_THREAD_STATS")!=nullptr;
  if(log&&ran>2.0){
    auto n=t.object->fields.find("_thread_name");
    const bool named=n!=t.object->fields.end()&&n->second.tag==ValueTag::Obj&&n->second.v.o;
    std::printf("[thread-stats] %s class=%s priority=%d %.2fms alive=%d\n",named?n->second.v.o->str.c_str():"?",
                t.object->class_name.c_str(),priority,ran,int(t.alive));
  }
#ifdef _WIN32
  if(!t.alive && t.fiber){DeleteFiber(t.fiber);t.fiber=nullptr;}
#endif
}
}
void script_thread_init(Jvm& vm,Object* object,const std::string& name){
  if(!object)return;
  if(auto* thread=find(vm,object);thread&&thread->alive)return;
  object->fields["_thread_name"]=Value::make_obj(vm.new_string(name));
  object->fields["_thread_alive"]=Value::make_int(0);
  object->fields["_thread_daemon"]=Value::make_int(0);
}
void script_thread_start(Jvm& vm,Object* object){
  if(!object)return;
  auto& s=state(vm);
  // A native unwinding on shutdown may attempt to launch another script.
  // Keep the set of stacks stable until the host has released all of them.
  if (s.shutting_down) return;
  // A stopped fiber can still own VM frames until it resumes to unwind.
  if(auto* thread=find(vm,object);thread&&thread->alive)return;
  if(!object->fields.contains("_thread_name"))
    script_thread_init(vm,object,object->class_name);
  auto& entry_state=s.threads[object];
  if(!entry_state)entry_state=std::make_unique<Thread>();
  auto& t=*entry_state;
  t=Thread{};
  t.scheduler=&s;
  t.object=object;
  t.order=++s.started;
#ifdef _WIN32
  t.fiber=CreateFiberEx(64*1024,1024*1024,FIBER_FLAG_FLOAT_SWITCH,entry,&t);
  t.alive=t.fiber!=nullptr;
#else
  try {
    t.fiber = boost::context::fiber(std::allocator_arg,
        boost::context::protected_fixedsize_stack(1024 * 1024),
        [&t](boost::context::fiber&& host) {
          t.host = std::move(host);
          run(t);
          return std::move(t.host);
        });
    t.alive = static_cast<bool>(t.fiber);
  } catch (const std::bad_alloc&) {
    // Match a failed CreateFiberEx and leave the object restartable.
    std::fprintf(stderr, "[thread] cannot allocate a script stack\n");
    t.alive = false;
  }
#endif
  object->fields["_thread_alive"]=Value::make_int(t.alive?1:0);
}
bool script_thread_alive(Jvm& vm,Object* o){auto* t=find(vm,o);return t&&t->alive&&!t->stopping;}
int script_thread_priority(Object* o){
  if(!o)return 0;auto i=o->fields.find("_thread_priority");
  return i!=o->fields.end()&&i->second.tag==ValueTag::Int?std::clamp(i->second.v.i,-10,10):0;
}
void script_thread_set_priority(Object* o,int priority){if(o)o->fields["_thread_priority"]=Value::make_int(std::clamp(priority,-10,10));}
void script_thread_set_daemon(Object* object,bool daemon){
  if(object&&object->fields.contains("_thread_name"))
    object->fields["_thread_daemon"]=Value::make_int(daemon?1:0);
}
void script_thread_stop(Jvm& vm,Object* o){
  auto* t=find(vm,o);if(!t||!t->alive)return;
  t->stopping=true;t->suspended=false;t->wake=0;
  o->fields["_thread_alive"]=Value::make_int(0);
  if(t->scheduler->current==t)throw Cancelled{};
}
void script_thread_suspend(Jvm& vm,Object* o,bool suspended){
  auto* t=find(vm,o);if(!t||!t->alive||t->stopping)return;t->suspended=suspended;
  if(suspended&&t->scheduler->current==t)yield(*t->scheduler);
}
bool script_thread_active(Jvm& vm){auto i=schedulers.find(&vm);return i!=schedulers.end()&&i->second->current;}
void script_thread_sleep(Jvm& vm,float ms){
  if(!std::isfinite(ms)||ms<0)ms=0;
  auto& s=state(vm);
  if (s.current) {
    // Cancellation must unwind in one resume. A cleanup handler cannot
    // yield a second time, or throw a second exception out of a destructor.
    if (s.current->stopping) {
      if (std::uncaught_exceptions()) return;
      throw Cancelled{};
    }
    s.current->wake = now() + double(ms) * .001;
    yield(s);
    return;
  }
  host_script_sleep(ms);
}
bool script_thread_checkpoint(Jvm& vm){
  auto i=schedulers.find(&vm);if(i==schedulers.end()||!i->second->current)return false;
  auto& s=*i->second;
  if(s.current->stopping)throw Cancelled{};
  if(host_clock_frame_locked()?--s.slice_checkpoints<=0:Clock::now()>=s.deadline){yield(s);return true;}
  return false;
}
void script_threads_tick(Jvm& vm){
  auto& s=state(vm);if(s.ticking||s.current)return;
#ifdef _WIN32
  if(!s.host){s.converted=!IsThreadAFiber();s.host=s.converted?ConvertThreadToFiberEx(nullptr,FIBER_FLAG_FLOAT_SWITCH):GetCurrentFiber();if(!s.host)return;}
#endif
  s.ticking=true;
  struct Guard{bool& b;~Guard(){b=false;}} guard{s.ticking};
  std::vector<Thread*> ready;
  for(auto& p:s.threads)if(p.second->alive&&!p.second->suspended&&p.second->wake<=now())ready.push_back(p.second.get());
  std::sort(ready.begin(),ready.end(),[](const Thread* a,const Thread* b){
    const int pa=script_thread_priority(a->object),pb=script_thread_priority(b->object);
    return pa!=pb?pa>pb:a->order<b->order;
  });
  const bool urgent=!ready.empty()&&script_thread_priority(ready.front()->object)==10;
  const auto frame_deadline=Clock::now()+std::chrono::milliseconds(urgent?16:8);
  // Frame-locked: the frame's budget in checkpoints the threads used.
  int frame_checkpoints=(urgent?16:8)*kCheckpointsPerMs;
  if(!ready.empty()) {
    const size_t start=s.next%ready.size();size_t ran=0;
    while(ran<ready.size()){
      auto* t=ready[(start+ran)%ready.size()];++ran;
      if(t->alive&&!t->suspended&&t->wake<=now()){
        resume(s,*t);
        // What the slice used; a thread that yields at once still costs one.
        frame_checkpoints-=std::max(1,s.slice_budget-std::max(0,s.slice_checkpoints));
      }
      if(host_clock_frame_locked()?frame_checkpoints<=0:Clock::now()>=frame_deadline)break;
    }
    s.next=(start+ran)%ready.size();
  }
  for(auto i=s.threads.begin();i!=s.threads.end();) {
    if(!i->second->alive && !i->second->fiber)i=s.threads.erase(i);
    else ++i;
  }
}
void script_threads_roots(Jvm& vm,const GcRootVisitor& visit){
  auto i=schedulers.find(&vm);if(i==schedulers.end())return;
  for(auto& p:i->second->threads)if(p.second->alive)visit(p.second->object);
}
void script_threads_shutdown(Jvm& vm){
  auto i=schedulers.find(&vm);if(i==schedulers.end())return;auto& s=*i->second;
  if (s.current || s.shutting_down) return;
  s.shutting_down = true;
  for(auto& p:s.threads){
    auto& t=*p.second;
    if(t.alive){
      t.stopping=true;
      t.suspended=false;
#ifdef _WIN32
      if (!s.host) {  // shutdown before the first scheduler tick
        t.object->fields["_thread_alive"] = Value::make_int(0);
        DeleteFiber(t.fiber);
        continue;
      }
#endif
      resume(s,t);  // unwind suspended native scopes before releasing the stack
    }
#ifdef _WIN32
    if(t.fiber)DeleteFiber(t.fiber);
#endif
  }
#ifdef _WIN32
  if(s.converted)ConvertFiberToThread();
#endif
  schedulers.erase(i);
}
}
