#include "standalone_test.hpp"
#include "slrr/gameref.hpp"
#include "slrr/jvm.hpp"
#include "slrr/skeleton.hpp"
using namespace slrr;
namespace {
struct Fixture { Object target, alias;Fixture(){gameref_upsert(&target,GameRefKind::PhysicsRef);gameref_upsert(&alias);gameref_bind_alias(&alias,&target);}~Fixture(){gameref_remove(&alias);gameref_remove(&target);} };
SLRR_TEST(mask){Fixture f;gameref_set_event_mask(&f.alias,3);SLRR_REQUIRE(gameref_get(&f.target)->event_mask==3);SLRR_REQUIRE(gameref_get(&f.target)->kind==GameRefKind::PhysicsRef);gameref_clear_event_mask(&f.alias,1);SLRR_REQUIRE(gameref_get(&f.target)->event_mask==2);}
SLRR_TEST(timer){Fixture f;gameref_add_timer(&f.alias,10,77);SLRR_REQUIRE(gameref_get(&f.target)->timers.size()==1);auto due=gameref_poll_timers(10);SLRR_REQUIRE(due.size()==1&&due[0].key==&f.target&&due[0].timer_id==77);SLRR_REQUIRE(gameref_poll_timers(10).empty());gameref_add_timer(&f.alias,20,88);gameref_remove_all_timers(&f.alias);SLRR_REQUIRE(gameref_poll_timers(30).empty());}
SLRR_TEST(unbound){Object ref;gameref_set_event_mask(&ref,4);gameref_add_timer(&ref,100,2);SLRR_REQUIRE(gameref_get(&ref)->kind==GameRefKind::GameType);SLRR_REQUIRE(gameref_get(&ref)->event_mask==4);SLRR_REQUIRE(gameref_get(&ref)->timers.size()==1);gameref_remove(&ref);}
// #621: removal uses the alias and children indexes instead of a full scan.
SLRR_TEST(removal){
  Object target,a,b,child,stale,other;
  gameref_upsert(&target);gameref_upsert(&other);
  SLRR_REQUIRE(gameref_bind_alias(&a,&target)&&gameref_bind_alias(&b,&target));
  SLRR_REQUIRE(gameref_bind_alias(&stale,&target));
  gameref_get(&stale); gameref_remove(&stale); // alias removed first
  SLRR_REQUIRE(gameref_bind_alias(&stale,&other)); // rebound elsewhere
  gameref_set_parent(&child,&a);
  SLRR_REQUIRE(gameref_get(&child)->parent==&target);
  gameref_remove(&target);
  SLRR_REQUIRE(!gameref_get(&target)&&!gameref_get(&a)&&!gameref_get(&b));
  SLRR_REQUIRE(gameref_get(&child)&&gameref_get(&child)->parent==nullptr);
  SLRR_REQUIRE(gameref_get(&stale)==gameref_get(&other));
  gameref_remove(&stale);gameref_remove(&child);gameref_remove(&other);
}
SLRR_TEST(bone_links){
  Object parent,c1,c2,moved,next;
  character_link_bone(&c1,&parent,1);character_link_bone(&c2,&parent,2);
  character_link_bone(&moved,&parent,3);character_link_bone(&moved,&next,4);
  character_forget(&parent);
  void* owner=nullptr;int bone=0;
  SLRR_REQUIRE(!character_linked_bone(&c1,&owner,&bone)&&!character_linked_bone(&c2,&owner,&bone));
  SLRR_REQUIRE(character_linked_bone(&moved,&owner,&bone)&&owner==&next&&bone==4);
  character_forget(&next);
  SLRR_REQUIRE(!character_linked_bone(&moved,&owner,&bone));
}
}
int main(){const standalone::Test tests[]={mask,timer,unbound,removal,bone_links};return standalone::run("gameref_alias",tests);}
