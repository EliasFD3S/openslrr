#include "slrr/section_machine.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/osd_registry.hpp"

#include <cstdio>

namespace slrr {
namespace {

constexpr const char* kSelectorOwner = "_host_selector_career_player";

Object* object_field(Object* object, const char* name) {
  if (!object) return nullptr;
  const auto field = object->fields.find(name);
  return field != object->fields.end() && field->second.tag == ValueTag::Obj
             ? field->second.v.o : nullptr;
}

void begin_selector_preview(Jvm& jvm, Object* selector) {
  if (!selector || selector->class_name != "java.game.CarSelect") return;
  const auto mode = selector->fields.find("Mode");
  auto* player = object_field(selector, "player");
  if (!player || object_field(selector, kSelectorOwner) ||
      mode == selector->fields.end() || mode->second.tag != ValueTag::Int ||
      mode->second.v.i != 0)
    return;
  const Value career = jvm.get_static("java.game.GameLogic", "player");
  if (career.tag != ValueTag::Obj || career.v.o != player) return;
  // MWM's standalone selector uses player.car as its preview slot. Keep the
  // career player available to the menu and its automatic saves.
  auto* preview_player = jvm.new_object("java.game.Player");
  selector->fields[kSelectorOwner] = Value::make_obj(player);
  selector->fields["player"] = Value::make_obj(preview_player);
  if (auto* take = object_field(selector, "TakeButton"))
    jvm.invoke_by_name(take->class_name, "disable", {Value::make_obj(take)}, false);
}

bool finish_selector_preview(Jvm& jvm, Object* selector, bool take_car) {
  auto* player = object_field(selector, kSelectorOwner);
  if (!player) return true;
  auto* preview = object_field(object_field(selector, "player"), "car");
  if (take_car && !preview) return false;
  auto* discarded = take_car ? object_field(player, "car") : preview;
  if (take_car) player->fields["car"] = Value::make_obj(preview);
  selector->fields["player"] = Value::make_obj(player);
  selector->fields.erase(kSelectorOwner);
  if (discarded && (!take_car || discarded != preview))
    jvm.invoke_by_name(discarded->class_name, "destroy",
                       {Value::make_obj(discarded)}, false);
  return true;
}

void call_lifecycle(Jvm* jvm, Object* target, const char* method, Object* other) {
  if (!jvm || !target) return;
  const std::string sig = "(Ljava.game.GameState;)V";
  if (jvm->natives().has(target->class_name, method, sig) ||
      jvm->find_class(target->class_name)) {
    jvm->invoke(target->class_name, method, sig,
                 {Value::make_obj(target), Value::make_obj(other)}, false);
  }
}

Object* ensure_player(Jvm* jvm, const std::string& player_name) {
  Object* player = nullptr;
  Value pv = jvm->get_static("java.game.GameLogic", "player");
  if (pv.tag == ValueTag::Obj) player = pv.v.o;
  if (!player) {
    player = jvm->new_object("java.game.Player");
    jvm->set_static("java.game.GameLogic", "player", Value::make_obj(player));
  }
  player->fields["name"] = Value::make_obj(jvm->new_string(player_name));
  // Racer.java defaults — needed for garage HUD (money / prestige strings).
  if (!player->fields.count("money") ||
      player->fields["money"].tag != ValueTag::Int)
    player->fields["money"] = Value::make_int(20000);  // INITIAL_PLAYER_MONEY
  if (!player->fields.count("prestige") ||
      player->fields["prestige"].tag != ValueTag::Float)
    player->fields["prestige"] = Value::make_float(0.3f);
  if (!player->fields.count("club") ||
      player->fields["club"].tag != ValueTag::Int)
    player->fields["club"] = Value::make_int(0);
  if (!player->fields.count("controller") ||
      player->fields["controller"].tag != ValueTag::Obj ||
      !player->fields["controller"].v.o) {
    Object* ctl = jvm->new_object("java.io.Controller");
    player->fields["controller"] = Value::make_obj(ctl);
  }
  return player;
}

}  // namespace

SectionMachine::SectionMachine(Jvm* jvm) : jvm_(jvm) {}

void SectionMachine::set_garage(Object* g) {
  garage_ = g;
  if (jvm_ && g)
    jvm_->set_static("java.game.GameLogic", "garage", Value::make_obj(g));
}

Object* SectionMachine::seed_player(const std::string& player_name) {
  return ensure_player(jvm_, player_name);
}

void SectionMachine::adopt_actual(Object* next) {
  if (next == actual_) return;
  auto* old = actual_;
  actual_ = next;
  actual_name_ = next ? next->class_name : "(null)";
  if (jvm_) {
    finish_selector_preview(*jvm_, old, false);
    begin_selector_preview(*jvm_, next);
  }
  std::printf("[section] adopt %s\n", actual_name_.c_str());
}

void SectionMachine::dispatch_osd_command(Object* handler, int32_t command) {
  if (!jvm_ || !handler || handler->class_name.empty()) return;
  if (handler == actual_ && object_field(handler, kSelectorOwner)) {
    const Value take = jvm_->get_static(handler->class_name, "CMD_OK");
    if (take.tag == ValueTag::Int && take.v.i == command &&
        !finish_selector_preview(*jvm_, handler, true))
      return;
  }
  if (host_commit_video_dialog(*jvm_, handler, command)) return;
  jvm_->invoke(handler->class_name, "osdCommand", "(I)V",
               {Value::make_obj(handler), Value::make_int(command)}, false);
}

bool SectionMachine::acknowledge_drive_notice() {
  // WarningDialog has a single OK button. Check the live wait and the
  // actual controls too, since a mod can change the button set.
  Object* notice = nullptr;
  for (const auto& w : osd_widgets()) {
    if (!w.handler || !host_wait_pending(w.handler) || w.dead || w.hidden ||
        w.group_hidden || w.background || w.no_hit || !w.button)
      continue;
    if (notice || w.disabled || w.cmd != 0 ||
        w.handler->class_name != "java.render.osd.dialog.WarningDialog")
      return false;
    notice = w.handler;
  }
  if (!notice) return false;
  // The handler can remove the widgets, so dispatch after the scan.
  dispatch_osd_command(notice, 0);
  return true;
}

void SectionMachine::change_active_section(Object* next) {
  Object* old = actual_;
  if (old) {
    std::printf("[section] exit %s\n", old->class_name.c_str());
    // A section owns its timers. exit() clears them or masks EVENT_TIME, and
    // Track keeps City's one-second tick through RaceSetup (the tick checks
    // actualState), so a section change must not drop them.
    call_lifecycle(jvm_, old, "exit", next);
  }
  actual_ = next;
  actual_name_ = next ? next->class_name : "(null)";
  jvm_->set_static("java.game.GameLogic", "actualState",
                   Value::make_obj(actual_));
  std::printf("[section] actual=%s\n", actual_name_.c_str());
  if (actual_) {
    std::printf("[section] enter %s\n", actual_->class_name.c_str());
    call_lifecycle(jvm_, actual_, "enter", old);
  }
}

bool SectionMachine::auto_new_career(const std::string& player_name) {
  if (!jvm_ || !garage_) return false;
  // Garage remembers the previous section for its return button. CMD_NEW
  // would wait for two dialogs before the input pump is running. Use the
  // same script initializer directly and leave the initial save to the user.
  if (!actual_ || actual_->class_name != "java.game.MainMenu")
    change_active_section(jvm_->new_object("java.game.MainMenu"));
  constexpr auto logic = "java.game.GameLogic";
  jvm_->invoke(logic, "loadDefaults", "()V", {}, true);
  const auto player = jvm_->get_static(logic, "player");
  const auto mode = jvm_->get_static(logic, "gameMode");
  if (player.tag != ValueTag::Obj || !player.v.o ||
      mode.tag != ValueTag::Int || mode.v.i != 1)  // GM_CARREER
    return false;

  // loadDefaults chooses the default portrait and resets the name.
  player.v.o->fields["name"] = Value::make_obj(
      jvm_->new_string(player_name.empty() ? "Player" : player_name));
  jvm_->set_static(logic, "carrerInProgress", Value::make_int(1));
  change_active_section(garage_);
  const auto state = jvm_->get_static(logic, "actualState");
  return state.tag == ValueTag::Obj && state.v.o == garage_;
}

}  // namespace slrr
