#pragma once

// Career script contract (#534). The host reads and writes members of the
// career script classes by name: java.game.GameLogic statics, Player and
// Vehicle fields, java.util.Config options. A mod may replace those classes.
// These helpers keep a lookup of a member the replacement no longer declares
// fail soft: the access behaves as before (a read returns whatever the slot
// holds, usually Void; a write still stores the host's value; a static call
// returns Void without running anything) and one log line names the missing
// class.member, once per member for the whole process.
//
// docs/scripting/career-contract.md lists every member, read or write, and
// why the host needs it. UI classes have their own helper (src/ui/ui_contract).

#include "slrr/types.hpp"

#include <string>
#include <vector>

namespace slrr {

class Jvm;
struct Object;

namespace script_contract {

enum class Member { StaticField, InstanceField, Method };

// True when class_fqn or one of its superclasses declares the member (a
// method of that name with any signature counts). With load, the class is
// loaded first, as Jvm::get_static and Jvm::invoke do. A class that cannot be
// found declares nothing.
bool declares(Jvm& jvm, const std::string& class_fqn, const std::string& member,
              Member kind, bool load = true);

// Logs "[script-contract] missing <class>.<member> ..." the first time this
// class.member is reported in the process. Returns true when it logged.
bool report_missing(const std::string& class_fqn, const std::string& member,
                    const char* use, bool class_found = true);

// Member names starting with '_' are host-private slots the host itself
// creates (for example GameLogic._autoNewPlayerName); they are never checked.

// Jvm::get_static, reporting the field once when the class does not declare it.
Value read_static(Jvm& jvm, const char* class_fqn, const char* field);
// The object read_static returns, or null for any other value.
Object* read_static_object(Jvm& jvm, const char* class_fqn, const char* field);
// Jvm::set_static, reporting the field once when the class does not declare
// it. The value is stored either way: other host code may read it back. A
// class that is not loaded yet is not loaded (or checked) here, because
// loading it would run its static initializers early.
void write_static(Jvm& jvm, const char* class_fqn, const char* field, Value value);
// Jvm::invoke of a static script method; reports the method once and returns
// Void when the class does not declare it.
Value call_static(Jvm& jvm, const char* class_fqn, const char* method,
                  const char* jni_sig, const std::vector<Value>& args);

// The field of object (Void when absent), reporting it once when the
// object's class does not declare it.
Value read_field(Jvm& jvm, Object* object, const char* field);
Object* read_field_object(Jvm& jvm, Object* object, const char* field);
// Stores the field, reporting it once when the object's class does not
// declare it.
void write_field(Jvm& jvm, Object* object, const char* field, Value value);

// "class.member" of every member reported so far, in report order.
std::vector<std::string> missing_members();
// Tests: forget the reported members so they log again.
void reset();

}  // namespace script_contract
}  // namespace slrr
