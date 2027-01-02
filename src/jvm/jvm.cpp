#include "slrr/game_path.hpp"
#include "slrr/jvm.hpp"
#include "slrr/scene_presentation.hpp"
#include "slrr/script_threads.hpp"
#include "slrr/script_events.hpp"
#include <optional>
#include "slrr/natives_boot.hpp"
#include "slrr/rpk_index.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <limits>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <unordered_map>

namespace slrr {
namespace {
ScriptFrameEnter g_frame_enter = nullptr;
ScriptFrameLeave g_frame_leave = nullptr;

struct ScriptFrameScope {
  bool entered;
  ScriptFrameScope(const std::string& owner, const std::string& method, Object* self,
                   const std::vector<Value>& args)
      : entered(script_frame_enter(owner, method, self, args)) {}
  ~ScriptFrameScope() {
    if (entered) script_frame_leave();
  }
  ScriptFrameScope(const ScriptFrameScope&) = delete;
  ScriptFrameScope& operator=(const ScriptFrameScope&) = delete;
};
}  // namespace

void set_script_frame_hooks(ScriptFrameEnter enter, ScriptFrameLeave leave) {
  g_frame_enter = enter;
  g_frame_leave = leave;
}

bool script_frame_enter(const std::string& owner, const std::string& method, Object* self,
                        const std::vector<Value>& args) {
  return g_frame_enter && g_frame_enter(owner, method, self, args);
}

void script_frame_leave() {
  if (g_frame_leave) g_frame_leave();
}

namespace {
Value declared_return(Value value, const std::string& descriptor) {
  // TREE expressions retain their numeric type. The method boundary applies
  // the declared conversion (e.g. Catalog InventoryItem_Part.getPrice(): int).
  const auto end=descriptor.find(')');
  if(value.tag!=ValueTag::Float || end==std::string::npos || end+1>=descriptor.size())return value;
  const char type=descriptor[end+1];
  if(type!='I' && type!='B' && type!='S' && type!='C' && type!='Z')return value;
  const double number=value.v.f;
  if(std::isnan(number))return Value::make_int(0);
  if(number>=std::numeric_limits<int32_t>::max())return Value::make_int(INT32_MAX);
  if(number<=std::numeric_limits<int32_t>::min())return Value::make_int(INT32_MIN);
  return Value::make_int(static_cast<int32_t>(number));
}
Value empty_method_result(const std::string& desc) {
  auto p=desc.find(')');if(p==std::string::npos||p+1>=desc.size())return Value::make_void();
  char t=desc[p+1];if(t=='L'||t=='[')return Value::make_obj(nullptr);
  if(t=='F'||t=='D')return Value::make_float(0);if(t!='V')return Value::make_int(0);return Value::make_void();
}

bool file_readable(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return static_cast<bool>(in);
}

constexpr uint32_t kNativeFlag = 0x40;

// String[] has no class file. MultiChoice.setValue calls size/elementAt on
// the choice list; when that list is still the array, those calls must
// return the slot or the following changeText underflows.
Value array_call(Object* recv, const std::string& method,
                  const std::vector<Value>& args) {
  if (!recv || !recv->is_array) return Value::make_void();
  if (method == "size" || method == "length")
    return Value::make_int(static_cast<int32_t>(recv->slots.size()));
  if (method == "elementAt" || method == "get") {
    int32_t idx = 0;
    if (!args.empty()) {
      if (args[0].tag == ValueTag::Int)
        idx = args[0].v.i;
      else if (args[0].tag == ValueTag::Float)
        idx = static_cast<int32_t>(args[0].v.f);
    }
    if (idx >= 0 && static_cast<size_t>(idx) < recv->slots.size())
      return recv->slots[static_cast<size_t>(idx)];
    return Value::make_obj(nullptr);
  }
  return Value::make_void();
}

float bits_to_float_u32(uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

}  // namespace

Jvm::Jvm(NativeRegistry* natives) : natives_(natives) {}
Jvm::~Jvm() { script_threads_shutdown(*this); script_events_shutdown(*this); }

double Jvm::advance_sim_time(double seconds) {
  constexpr double max_step = 0.1;
  if (!std::isfinite(seconds) || seconds <= 0.0) return 0.0;
  const double elapsed = std::clamp(seconds * time_warp_, 0.0, max_step);
  sim_time_ += elapsed;
  return elapsed;
}

float Jvm::time_warp(float scale) {
  const float previous = time_warp_;
  if (std::isfinite(scale) && scale >= 0.0f) time_warp_ = scale;
  return previous;
}

void Jvm::halt_unbound(const std::string& owner, const std::string& method,
                       const std::string& jni) {
  if (unbound_.empty()) {
    unbound_ = owner + "." + method + " " + jni;
    std::fprintf(stderr, "[jvm] unbound native %s\n", unbound_.c_str());
    std::fflush(stderr);
  }
  throw std::runtime_error(unbound_);
}

void Jvm::set_game_root(std::string root) {
  game_root_ = std::move(root);
  gc_finalizer_cache_.clear();
}

namespace {

std::string lower_name(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// sl/Scripts folders (#763). Every folder holds package java.game, so class
// names, RPK references, car scripts and saves stay as in the stock game. The
// game's own domains come first in this order; any other folder (a mod's)
// follows, sorted by name without case. A class name may live in one folder
// only: two copies stop the game instead of one silently winning.
const char* const kScriptDomains[] = {"game", "menus", "garage", "shops", "scenes", "racing"};

std::vector<std::string> script_folders(const std::filesystem::path& scripts_root) {
  std::vector<std::pair<std::pair<size_t, std::string>, std::string>> found;
  std::error_code error;
  if (!std::filesystem::is_directory(scripts_root, error)) return {};
  for (const auto& entry : std::filesystem::directory_iterator(scripts_root, error)) {
    std::error_code type_error;
    if (!entry.is_directory(type_error)) continue;
    const std::string name = entry.path().filename().string();
    const std::string key = lower_name(name);
    if (key == "src") continue;
    size_t rank = std::size(kScriptDomains);
    for (size_t i = 0; i < std::size(kScriptDomains); ++i)
      if (key == kScriptDomains[i]) rank = i;
    found.push_back({{rank, key}, name});
  }
  std::sort(found.begin(), found.end());
  std::vector<std::string> folders;
  for (auto& folder : found) folders.push_back(std::move(folder.second));
  return folders;
}

// Map script folders (#765): every `Scripts` folder under maps/ holds the
// java.game classes of the map whose files sit beside it (maps/city/Scripts
// is Valo City's, maps/Addon_Maps/<Map>/Scripts an add-on's). They load after
// the sl/Scripts folders, sorted by path without case, so other scripts can
// name a map's classes before the map is entered.
std::vector<std::string> map_script_folders(const std::filesystem::path& game_root) {
  std::vector<std::pair<std::string, std::string>> found;
  std::error_code error;
  const auto maps = game_path(game_root / "maps");
  if (!std::filesystem::is_directory(maps, error)) return {};
  for (auto it = std::filesystem::recursive_directory_iterator(maps, error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    std::error_code type_error;
    if (!it->is_directory(type_error)) continue;
    const std::string name = lower_name(it->path().filename().string());
    if (name == "src") {
      it.disable_recursion_pending();
      continue;
    }
    if (name != "scripts") continue;
    const std::string rel = it->path().lexically_relative(game_root).generic_string();
    found.push_back({lower_name(rel), rel});
  }
  std::sort(found.begin(), found.end());
  std::vector<std::string> folders;
  for (auto& folder : found) folders.push_back(std::move(folder.second));
  return folders;
}

}  // namespace

bool Jvm::bootstrap_classpath() {
  gc_finalizer_cache_.clear();
  classpath_ready_ = false;
  classpath_error_.clear();
  if (game_root_.empty()) {
    std::fprintf(stderr, "[jvm] bootstrap: empty game_root\n");
    return false;
  }
  classpath_ = {
      {"system/Scripts/lang", "java.lang"},
      {"system/Scripts/io", "java.io"},
      {"system/Scripts/util", "java.util"},
      {"system/Scripts/util/resource", "java.util.resource"},
      {"system/Scripts/render", "java.render"},
      {"system/Scripts/render/osd", "java.render.osd"},
      {"system/Scripts/render/osd/dialog", "java.render.osd.dialog"},
      {"system/Scripts/sound", "java.sound"},
  };
  // Each sl/Scripts folder in load order (see kScriptDomains), then each
  // map's Scripts folder (map_script_folders).
  std::unordered_map<std::string, std::string> script_class_files;
  std::vector<std::string> script_dirs;
  for (const auto& folder : script_folders(game_path(std::filesystem::path(game_root_) / "sl" / "Scripts")))
    script_dirs.push_back("sl/Scripts/" + folder);
  for (auto& folder : map_script_folders(std::filesystem::path(game_root_)))
    script_dirs.push_back(std::move(folder));
  for (const auto& dir : script_dirs) {
    classpath_.push_back({dir, "java.game"});
    std::error_code list_error;
    for (const auto& file :
         std::filesystem::directory_iterator(game_path(std::filesystem::path(game_root_) / dir), list_error)) {
      std::error_code type_error;
      const auto& path = file.path();
      if (!file.is_regular_file(type_error) || lower_name(path.extension().string()) != ".class")
        continue;
      const std::string rel = dir + "/" + path.filename().string();
      const auto [first, inserted] =
          script_class_files.try_emplace(lower_name(path.stem().string()), rel);
      if (!inserted)
        classpath_error_ += "java.game." + path.stem().string() + ": " + first->second + " and " + rel + "\n";
    }
  }
  if (!classpath_error_.empty()) {
    classpath_error_ =
        "The same script class is in two script folders (sl/Scripts or a map's Scripts). Keep one copy of each:\n" +
        classpath_error_;
    std::fprintf(stderr, "[jvm] %s", classpath_error_.c_str());
    std::fflush(stderr);
    return false;
  }
  classpath_.insert(classpath_.end(), {
      {"parts/scripts", "java.game.parts"},
      {"parts/scripts/bodypart", "java.game.parts.bodypart"},
      {"parts/accessories/scripts", "java.game.parts.accessories"},
  });
  // Engine/running-gear base classes live below parts/scripts. Resource
  // classes in individual car packs add their own directory when loaded.
  std::error_code directory_error;
  const auto parts_root = game_path(std::filesystem::path(game_root_) / "parts/scripts");
  if(std::filesystem::is_directory(parts_root,directory_error))
    for(const auto& entry:std::filesystem::recursive_directory_iterator(parts_root))if(entry.is_directory()) {
      auto suffix=entry.path().lexically_relative(parts_root).generic_string();
      std::string package="java.game.parts."+suffix;std::replace(package.begin(),package.end(),'/','.');
      classpath_.push_back({"parts/scripts/"+suffix,package});
    }
  // Any other system/Scripts folder is its java.* package, as in the stock
  // engine: system/Scripts/render/osdx holds java.render.osdx.
  const auto system_root = game_path(std::filesystem::path(game_root_) / "system/Scripts");
  if(std::filesystem::is_directory(system_root,directory_error))
    for(const auto& entry:std::filesystem::recursive_directory_iterator(system_root,directory_error)) {
      if(!entry.is_directory())continue;
      const auto suffix=entry.path().lexically_relative(system_root).generic_string();
      if(suffix=="src"||suffix.ends_with("/src")||suffix.find("/src/")!=std::string::npos)continue;
      std::string package="java."+suffix;std::replace(package.begin(),package.end(),'/','.');
      const std::string dir="system/Scripts/"+suffix;
      if(std::none_of(classpath_.begin(),classpath_.end(),[&](const auto& root){return root.first==dir;}))
        classpath_.push_back({dir,package});
    }
  // Resolve directory spelling once. A missing optional class can be
  // probed on every allocation. Never rescan the entire path per probe.
  for (auto& [dir, package] : classpath_) {
    const auto disk = game_path(std::filesystem::path(game_root_) / dir);
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(disk, ec);
    if (!ec) dir = absolute.lexically_normal().string();
  }
  classpath_ready_ = true;
  std::printf("[jvm] classpath ready (%zu roots) under %s\n", classpath_.size(),
              game_root_.c_str());
  return true;
}

std::string Jvm::resolve_class_path(const std::string& fqn) const {
  const auto slash = fqn.find_last_of('.');
  const std::string simple =
      slash == std::string::npos ? fqn : fqn.substr(slash + 1);
  const std::string pkg =
      slash == std::string::npos ? std::string() : fqn.substr(0, slash);

  // Search the requested package before trying the other roots. Keep
  // live directory checks so compileAll can publish new classes at runtime.
  for (int pass = 0; pass < (pkg.empty() ? 1 : 2); ++pass) {
    for (const auto& [dir, package] : classpath_) {
      if (!pkg.empty() && (package == pkg) != (pass == 0)) continue;
      std::error_code ec;
      if (!std::filesystem::is_directory(dir, ec)) continue;
      const auto path = game_path(std::filesystem::path(dir) / (simple + ".class")).string();
      if (file_readable(path)) return path;
    }
  }
  return {};
}

void Jvm::seed_static_fields(const TufaClass& cls) {
  // PE Class_ensureInitialized runs each static field's init TREE. Seed only
  // simple literal trees (`static final int CMD_* = N`) — skip new/call bodies
  // so we don't overwrite host-set object statics with a stray argc int.
  const std::string owner = cls.name();
  if (owner.empty()) return;
  auto& rid_fields = static_rids_[owner];
  rid_fields.clear();
  // Record once, including the negative result for ordinary integer constants.
  std::unordered_set<std::string> checked;
  for (const auto& f : cls.static_fields) {
    const auto name = cls.utf8(f.name);
    if (f.tree == kTufaNone || f.tree >= cls.trees.size() || !checked.insert(name).second)
      continue;
    const auto& tree = cls.trees[f.tree];
    if (tree.size() > 8) continue;
    for (const auto& n : tree)
      if (n.op == 0x0e && n.wide) rid_fields[name].push_back(cls.resource(n.imm));
  }
  for (const auto& f : cls.static_fields) {
    const std::string fname = cls.utf8(f.name);
    if (fname.empty()) continue;
    if (f.tree == kTufaNone || f.tree >= cls.trees.size()) continue;
    const auto& tree = cls.trees[f.tree];
    if (tree.empty() || tree.size() > 8) continue;
    Value lit = Value::make_void();
    bool complex = false;
    bool negate_next = false;
    for (const auto& n : tree) {
      // Allow: expr/literal markers, int/float/rid/null, end/ret.
      // Unary neg is an expr tag (imm 22). `-1.2` is a positive literal
      // plus that tag; applying it keeps CREDITS_TOP negative.
      if (n.op == 0x07 && n.wide && n.imm == 22) {
        if (lit.tag == ValueTag::Float)
          lit.v.f = -lit.v.f;
        else if (lit.tag == ValueTag::Int)
          lit.v.i = -lit.v.i;
        else
          negate_next = true;
      } else if (n.op == 0x0b && n.wide) {  // int
        lit = Value::make_int(static_cast<int32_t>(n.imm));
        if (negate_next) {
          lit.v.i = -lit.v.i;
          negate_next = false;
        }
      } else if (n.op == 0x0a && n.wide) {  // float
        lit = Value::make_float(bits_to_float_u32(n.imm));
        if (negate_next) {
          lit.v.f = -lit.v.f;
          negate_next = false;
        }
      } else if (n.op == 0x0e && n.wide) {
        // imm = CONS Resource index, not the local typeid (same as TREE rid).
        try {
          const auto rid = cls.resource(n.imm);
          lit = Value::make_int(static_cast<int32_t>(
              rpk_resolve_resource(rid.pack, rid.id)));
        } catch (...) {
          lit = Value::make_int(0);
        }
      }
      else if (n.op == 0x0c)  // null
        lit = Value::make_obj(nullptr);
      else if (n.op == 0x09 && n.wide)  // string literal (Config.version)
        lit = Value::make_obj(new_string(cls.utf8(n.imm)));
      else if (n.op == 0x07 || n.op == 0x10 || n.op == 0x2a || n.op == 0x2b ||
               n.op == 0x29)
        continue;
      else {
        complex = true;
        break;
      }
    }
    if (complex || lit.tag == ValueTag::Void) continue;
    statics_[owner][fname] = lit;
  }
}

namespace {
bool tree_has_call(const std::vector<TufaNode>& tree) {
  for (const auto& n : tree) {
    if (n.op == 0x24 || n.op == 0x25 || n.op == 0x26) return true;
  }
  return false;
}
}  // namespace

void Jvm::enrich_static_fields(const TufaClass& cls) {
  // Literal seeding keeps the last float of `4.0/3.0` and skips
  // `new ResourceRef(...)`. Re-run those trees once the class is registered.
  const std::string owner = cls.name();
  if (owner.empty() || field_init_depth_ > 6) return;
  ++field_init_depth_;
  for (const auto& f : cls.static_fields) {
    if (f.tree == kTufaNone || f.tree >= cls.trees.size()) continue;
    const auto& tree = cls.trees[f.tree];
    if (tree.empty() || tree.size() > 48) continue;
    bool has_new = false;
    for (const auto& n : tree)
      if (n.op == 0x21) has_new = true;
    const bool call = tree_has_call(tree);
    // `new ResourceRef(MW_Mod:0xABC)` is a call. Skip other calls so a stray
    // argc int cannot overwrite a host static. Keep the constructed object.
    if (call && !has_new) continue;
    // A qualified static field read is a path with two segments: the
    // declaring class and the field. It needs the evaluator even when it
    // contains no operators or calls.
    const bool static_read =
        tree.size() == 4 && tree[0].op == 0x11 && tree[0].imm == 2 &&
        tree[1].op == 0x19 && tree[2].op == 0x1b && tree[3].op == 0x10;
    bool rich = has_new || static_read;
    for (const auto& n : tree) {
      if (n.op == 0x07 && n.wide && n.imm >= 15 && n.imm <= 22) rich = true;
      // `new String[n]` (CLUBNAMES, speedymen). Expr 31 is the array alloc.
      if (n.op == 0x07 && n.wide && n.imm == 31) rich = true;
    }
    if (!rich) continue;
    const std::string fname = cls.utf8(f.name);
    if (fname.empty()) continue;
    TufaMember m = f;
    if (m.locals < 1) m.locals = 1;
    TreeEvalResult tr;
    try {
      tr = tree_eval(this, cls, m, nullptr, {});
    } catch (const std::exception& error) {
      std::fprintf(stderr,"[jvm] static initializer %s.%s: %s\n",owner.c_str(),fname.c_str(),error.what());
      continue;
    }
    if (!tr.ok || tr.value.tag == ValueTag::Void) continue;
    if (call && tr.value.tag != ValueTag::Obj) continue;
    statics_[owner][fname] = tr.value;
  }
  --field_init_depth_;
}

void Jvm::apply_field_defaults(Object* obj) {
  if (!obj || field_init_depth_ > 6) return;
  ++field_init_depth_;
  std::vector<const TufaClass*> chain;
  std::string cur = obj->class_name;
  for (int i = 0; i < 24 && !cur.empty(); ++i) {
    const TufaClass* c = find_class(cur);
    // MainMenuDialog is constructed before OptionsDialog is loaded.
    // Field trees (Style butt0 / Menu_Left) live on the superclass; skipping
    // them left every options page with a null style.
    if (!c) {
      load_class(cur);
      c = find_class(cur);
    }
    if (!c) break;
    chain.push_back(c);
    cur = c->super_name();
  }
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    const TufaClass* c = *it;
    for (const auto& f : c->instance_fields) {
      if (f.tree == kTufaNone || f.tree >= c->trees.size()) continue;
      const auto& tree = c->trees[f.tree];
      // Keep call trees. `actId = startId + Math.random()*(n)` is the
      // character id; skipping it left the portrait on resource 0.
      if (tree.empty() || tree.size() > 48) continue;
      const std::string fname = c->utf8(f.name);
      if (fname.empty()) continue;
      const std::string desc = c->utf8(f.descriptor);
      const bool log_fail = desc.find("Style") != std::string::npos;
      TufaMember m = f;
      m.flags &= ~0x08u;
      if (m.locals < 1) m.locals = 1;
      TreeEvalResult tr;
      try {
        tr = tree_eval(this, *c, m, obj, {});
      } catch (const std::exception& e) {
        if (log_fail)
          std::fprintf(stderr, "[jvm] field init %s.%s: %s\n",
                       c->name().c_str(), fname.c_str(), e.what());
        continue;
      }
      if (!tr.ok || tr.value.tag == ValueTag::Void) {
        if (log_fail && !tr.ok)
          std::fprintf(stderr, "[jvm] field init %s.%s: %s\n",
                       c->name().c_str(), fname.c_str(), tr.error.c_str());
        continue;
      }
      Value stored = tr.value;
      if (desc == "I" && stored.tag == ValueTag::Float)
        stored = Value::make_int(static_cast<int32_t>(stored.v.f));
      else if (desc == "F" && stored.tag == ValueTag::Int)
        stored = Value::make_float(static_cast<float>(stored.v.i));
      obj->fields[fname] = stored;
    }
  }
  --field_init_depth_;
}

namespace {
std::string class_file_key(const std::string& path) {
  std::error_code error;
  auto absolute = std::filesystem::absolute(path, error);
  std::string key = (error ? std::filesystem::path(path) : absolute).lexically_normal().string();
#if defined(_WIN32) || defined(__APPLE__)
  std::transform(key.begin(), key.end(), key.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
  return key;
}
std::string lower_ascii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}
}  // namespace

const TufaClass* Jvm::find_class_in_file(const std::string& input) const {
  const auto path = game_path(input).string();
  if (const auto moved = moved_script_path(path); !moved.empty()) return find_class_in_file(moved);
  const auto it = file_classes_.find(class_file_key(path));
  if (it == file_classes_.end() || it->second.empty()) return nullptr;
  const std::string stem = lower_ascii(std::filesystem::path(path).stem().string());
  for (const auto& name : it->second) {
    const auto dot = name.find_last_of('.');
    if (lower_ascii(dot == std::string::npos ? name : name.substr(dot + 1)) == stem)
      return find_class(name);
  }
  return find_class(it->second.front());
}

// A resource that names a stock sl/Scripts path (Test_Track.rpk names
// sl\Scripts\Game\TestTrack.class) still finds the class after it moved to
// another sl/Scripts folder (#763): every folder holds java.game.
std::string Jvm::moved_script_path(const std::string& path) const {
  if (game_root_.empty() || file_readable(path)) return {};
  std::error_code error;
  const auto file = std::filesystem::weakly_canonical(std::filesystem::absolute(path, error), error);
  const auto scripts = std::filesystem::weakly_canonical(
      std::filesystem::absolute(game_path(std::filesystem::path(game_root_) / "sl" / "Scripts"), error), error);
  const std::string rel = file.lexically_relative(scripts).generic_string();
  if (rel.empty() || rel.compare(0, 2, "..") == 0) return {};
  for (const auto& root : classpath_) {
    if (root.second != "java.game") continue;
    const auto moved = game_path(std::filesystem::path(game_root_) / root.first / file.filename()).string();
    if (moved != path && file_readable(moved)) return moved;
  }
  return {};
}

bool Jvm::load_class_file(const std::string& input) {
  const auto path = game_path(input).string();
  if (const auto moved = moved_script_path(path); !moved.empty()) return load_class_file(moved);
  const std::string path_key = class_file_key(path);
  if (loaded_paths_.contains(path_key)) return true;
  if (!loading_paths_.insert(path_key).second) return true;
  struct LoadingGuard {
    std::unordered_set<std::string>* set;
    std::string path;
    ~LoadingGuard() { set->erase(path); }
  } guard{&loading_paths_, path_key};

  std::vector<TufaClass> blobs;
  std::string err;
  if (!tufa_load_file(path, &blobs, &err)) {
    std::fprintf(stderr, "[jvm] TUFA load failed %s: %s\n", path.c_str(),
                 err.c_str());
    return false;
  }
  auto& defined = file_classes_[path_key];
  defined.clear();
  for (auto& cls : blobs) {
    const std::string name = cls.name();
    defined.push_back(name);
    // A class definition and its trees must outlive every executing/suspended
    // frame. A different container may still introduce unseen sibling classes.
    if (by_name_.contains(name)) continue;
    auto dot=name.find_last_of('.');
    if(dot!=std::string::npos){
      auto directory=std::filesystem::absolute(path).parent_path().string();
      std::string package=name.substr(0,dot);
      auto candidate=std::make_pair(directory,package);
      if(std::find(classpath_.begin(),classpath_.end(),candidate)==classpath_.end())classpath_.push_back(candidate);
    }
    auto [entry, inserted] = by_name_.try_emplace(name, std::move(cls));
    if (inserted) {
      numeric_calls_.clear();  // a short class name may now resolve differently
      typed_calls_.clear();
      field_kinds_.clear();
      gc_finalizer_cache_.clear();
      seed_static_fields(entry->second);
      enrich_static_fields(entry->second);
    }
  }
  if (blobs.empty()) return false;
  loaded_paths_.insert(path_key);
  return true;
}

bool Jvm::load_class(const std::string& fqn_or_path) {
  if (fqn_or_path.size() >= 6 && fqn_or_path[fqn_or_path.size() - 6] == '.' &&
      game_lower(fqn_or_path.substr(fqn_or_path.size() - 6)) == ".class")
    return load_class_file(fqn_or_path);

  if (!classpath_ready_) {
    std::fprintf(stderr, "[jvm] load_class: classpath not ready\n");
    return false;
  }
  if (find_class(fqn_or_path)) return true;
  // Array descriptors (`[I`, `[Ljava.lang.Object;`) are not class files.
  // Logging each miss stalled dialog construction on the console.
  if (!fqn_or_path.empty() && fqn_or_path[0] == '[') return false;

  const std::string path = resolve_class_path(fqn_or_path);
  if (path.empty()) {
    std::fprintf(stderr, "[jvm] class not found: %s\n", fqn_or_path.c_str());
    return false;
  }
  if (!load_class_file(path)) return false;
  return find_class(fqn_or_path) != nullptr;
}

const TufaClass* Jvm::find_class(const std::string& fqn) const {
  auto it = by_name_.find(fqn);
  if (it != by_name_.end()) return &it->second;
  const auto slash = fqn.find_last_of('.');
  if (slash != std::string::npos) {
    it = by_name_.find(fqn.substr(slash + 1));
    if (it != by_name_.end()) return &it->second;
  } else {
    // Field refs sometimes name the class without its package. Reloading
    // that short name re-runs static init and recurses.
    const std::string suffix = "." + fqn;
    for (const auto& kv : by_name_) {
      if (kv.first.size() >= suffix.size() &&
          kv.first.compare(kv.first.size() - suffix.size(), suffix.size(),
                           suffix) == 0)
        return &kv.second;
    }
  }
  return nullptr;
}

Object* Jvm::new_object(const std::string& class_fqn) {
  GcCallScope gc_scope(gc_call_depth_);
  if (!find_class(class_fqn)) load_class(class_fqn);
  auto obj = std::make_unique<Object>();
  obj->class_name = class_fqn;
  obj->identity_hash = gc_next_identity_++;
  ++gc_allocated_;
  Object* raw = obj.get();
  heap_.push_back(std::move(obj));
  heap_members_.insert(raw);
  std::optional<RootScope> roots;
  if(script_thread_active(*this))roots.emplace(*this,[&](const GcRootVisitor& visit){visit(raw);});
  apply_field_defaults(raw);
  return raw;
}

int Jvm::tree_field_kind(const std::string& owner, const std::string& field) {
  // `[T.length` is stored on the array object, not on a class.
  if (owner.empty() || field.empty() || owner[0] == '[') return 0;
  const auto* root = find_class(owner);
  if (!root) {
    load_class(owner);
    root = find_class(owner);
  }
  if (!root) return 0;
  auto& kinds = field_kinds_[root];
  if (const auto found = kinds.find(field); found != kinds.end()) return found->second;
  const auto* c = root;
  for (int depth = 0; depth < 48 && c; ++depth) {
    for (const auto& sf : c->static_fields)
      if (c->utf8(sf.name) == field) return kinds[field] = 1;
    for (const auto& inf : c->instance_fields)
      if (c->utf8(inf.name) == field) return kinds[field] = 2;
    const std::string next = c->super_name();
    if (next.empty() || next == c->name()) break;
    c = find_class(next);
  }
  return 0;
}

bool Jvm::tree_instance_of(Object* obj, const std::string& type) {
  if (!obj || type.empty() || obj->class_name.empty()) return false;
  auto& known = instance_of_cache_[obj->class_name];
  if (const auto found = known.find(type); found != known.end()) return found->second;
  std::string cur = obj->class_name;
  for (int i = 0; i < 24 && !cur.empty(); ++i) {
    if (cur == type) return known[type] = true;
    const TufaClass* c = find_class(cur);
    if (!c) {
      if (!load_class(cur)) return false;
      c = find_class(cur);
      if (!c) return false;
    }
    std::string next = c->super_name();
    if (next.empty() || next == cur) return known[type] = false;
    cur = std::move(next);
  }
  return false;
}

Object* Jvm::new_string(const std::string& utf8) {
  Object* o = new_object("java.lang.String");
  o->str = utf8;
  return o;
}

int Jvm::count_args(const std::string& jni_sig) {
  if (jni_sig.empty() || jni_sig[0] != '(') return -1;
  int n = 0;
  for (size_t i = 1; i < jni_sig.size() && jni_sig[i] != ')';) {
    const char c = jni_sig[i];
    if (c == 'L') {
      while (i < jni_sig.size() && jni_sig[i] != ';') ++i;
      if (i < jni_sig.size()) ++i;  // consume ';'
      ++n;
    } else if (c == '[') {
      while (i < jni_sig.size() && jni_sig[i] == '[') ++i;
      if (i < jni_sig.size() && jni_sig[i] == 'L') {
        while (i < jni_sig.size() && jni_sig[i] != ';') ++i;
        if (i < jni_sig.size()) ++i;
      } else if (i < jni_sig.size()) {
        ++i;  // primitive array element
      }
      ++n;
    } else {
      ++i;
      ++n;
    }
  }
  return n;
}

// Soft TUFA often stores ctor/method descriptors as "(…)V" or bare "(…)" /
// "(…)". Compare arg lists; treat missing return as void.
bool descriptor_match(const std::string& a, const std::string& b) {
  if (a == b) return true;
  auto norm = [](std::string s) {
    if (s.empty() || s[0] != '(') return s;
    const auto rp = s.find(')');
    if (rp == std::string::npos) return s;
    if (rp + 1 >= s.size()) s.push_back('V');
    return s;
  };
  return norm(a) == norm(b);
}

const TufaMember* Jvm::find_method(const TufaClass& cls,
                                   const std::string& method,
                                   const std::string& jni_sig,
                                   bool prefer_static) const {
  auto scan = [&](const std::vector<TufaMember>& methods) -> const TufaMember* {
    for (const auto& m : methods) {
      if (cls.utf8(m.name) == method &&
          descriptor_match(cls.utf8(m.descriptor), jni_sig))
        return &m;
    }
    return nullptr;
  };
  if (prefer_static) {
    if (const TufaMember* m = scan(cls.static_methods)) return m;
    return scan(cls.instance_methods);
  }
  if (const TufaMember* m = scan(cls.instance_methods)) return m;
  return scan(cls.static_methods);
}

const TufaMember* Jvm::find_method_by_name(
    const TufaClass& cls, const std::string& method, int argc,
    bool prefer_static, const std::vector<Value>* runtime, int* match_score) const {
  if(match_score)*match_score=-100000;
  // Two createButton overloads share argc. Match the live tags
  // (String,int) against (int,String) instead of taking the first one.
  auto score = [&](const std::string& jni) -> int {
    if (!runtime || jni.empty() || jni[0] != '(') return 0;
    int s = 0;
    size_t i = 1;
    size_t ai = 0;
    while (i < jni.size() && jni[i] != ')') {
      if (ai >= runtime->size()) return -1000;
      const Value& a = (*runtime)[ai];
      const size_t parameter_begin = i;
      const bool array = jni[i] == '[';
      char c = jni[i];
      if (c == '[') {
        while (i < jni.size() && jni[i] == '[') ++i;
        c = i < jni.size() ? jni[i] : 0;
      }
      if (array) {
        if (c == 'L') while (i < jni.size() && jni[i] != ';') ++i;
        if (i < jni.size()) ++i;
        const auto type = jni.substr(parameter_begin, i - parameter_begin);
        if (a.tag != ValueTag::Obj) s -= 4;
        else if (!a.v.o) s += 2;
        else if (a.v.o->is_array && a.v.o->class_name == type) s += 8;
        else s += 1;
      } else if (c == 'L' || jni[i] == 'L') {
        const size_t begin = (i < jni.size() && jni[i] == 'L') ? i + 1 : i;
        while (i < jni.size() && jni[i] != ';') ++i;
        std::string typ = jni.substr(begin, i - begin);
        for (char& ch : typ)
          if (ch == '/') ch = '.';
        if (i < jni.size()) ++i;
        // Any object used to score the same, so File.write(ResourceRef)
        // (declared before write(String)) won and stored player.name as
        // id 0. Load then read a zero length and the header became "null".
        if (a.tag != ValueTag::Obj)
          s -= 4;
        else if (!a.v.o)
          s += 2;  // null is a reference, never an int/float overload tie.
        else if (!typ.empty() &&
                 const_cast<Jvm*>(this)->tree_instance_of(a.v.o, typ))
          s += 8;
        else
          s += 1;
      } else if (c == 'F' || c == 'D') {
        ++i;
        if (a.tag == ValueTag::Float) s += 3;
        else if (a.tag == ValueTag::Int) s += 1;
        else s -= 4;
      } else if (c == 'I' || c == 'Z' || c == 'B' || c == 'S' || c == 'C' ||
                 c == 'J') {
        ++i;
        if (a.tag == ValueTag::Int) s += 3;
        else if (a.tag == ValueTag::Float) s += 0;
        else s -= 4;
      } else {
        ++i;
      }
      ++ai;
    }
    if (ai != runtime->size()) return -1000;
    return s;
  };
  auto scan = [&](const std::vector<TufaMember>& methods) -> const TufaMember* {
    const TufaMember* fallback = nullptr;
    const TufaMember* best = nullptr;
    int best_score = -100000;
    for (const auto& m : methods) {
      if (cls.utf8(m.name) != method) continue;
      if (argc < 0) return &m;
      const auto& desc = cls.utf8(m.descriptor);
      const int n = count_args(desc);
      if (n != argc) {
        // Constructors are not inherited and must match arity. A 5-arg
        // super() on a 4-arg <init> used to shift every argument.
        if (!fallback && method != "<init>") fallback = &m;
        continue;
      }
      const int sc = score(desc);
      if (!best || sc > best_score) {
        best = &m;
        best_score = sc;
      }
    }
    if(match_score&&(best||fallback))*match_score=best?best_score:-10000;
    return best ? best : fallback;
  };
  if (prefer_static) {
    if (const TufaMember* m = scan(cls.static_methods)) return m;
    return scan(cls.instance_methods);
  }
  if (const TufaMember* m = scan(cls.instance_methods)) return m;
  return scan(cls.static_methods);
}

const NativeFn* Jvm::find_native(const std::string& class_name, const std::string& method,
                                 const std::string& jni_sig, std::string* out_registry_key) const {
  auto hit = [&](const std::string& key) {
    const auto* fn = natives_->find(key, method, jni_sig);
    if (fn && out_registry_key) *out_registry_key = key;
    return fn;
  };
  if (const auto* fn = hit(class_name)) return fn;
  const auto dot = class_name.find_last_of('.');
  if (dot == std::string::npos) {
    // Short TUFA name → probe classpath packages (GameType → java.lang.GameType).
    for (const auto& root : classpath_) {
      if (const auto* fn = hit(root.second + "." + class_name)) return fn;
    }
    return nullptr;
  }
  return hit(class_name.substr(dot + 1));
}

bool Jvm::find_native_owner(const std::string& class_fqn,
                            const std::string& method,
                            const std::string& jni_sig,
                            std::string* out_owner_fqn) const {
  // Stock PE: native table is per declaring class; calls on SplashScreen
  // resolve GameType.setEventMask etc. by walking super.
  std::string cur = class_fqn;
  for (int depth = 0; depth < 48 && !cur.empty(); ++depth) {
    if (find_native(cur, method, jni_sig, out_owner_fqn)) return true;
    const_cast<Jvm*>(this)->load_class(cur);
    const TufaClass* c = find_class(cur);
    if (!c) break;
    cur = c->super_name();
  }
  return false;
}

const TufaMember* Jvm::find_method_inherited(const std::string& class_fqn,
                                             const std::string& method,
                                             const std::string& jni_sig,
                                             bool prefer_static,
                                             std::string* out_owner_fqn) const {
  std::string cur = class_fqn;
  for (int depth = 0; depth < 48 && !cur.empty(); ++depth) {
    const TufaClass* c = find_class(cur);
    if (!c && const_cast<Jvm*>(this)->load_class(cur)) c = find_class(cur);
    if (!c) break;
    if (const TufaMember* m = find_method(*c, method, jni_sig, prefer_static)) {
      if (out_owner_fqn) *out_owner_fqn = cur;
      return m;
    }
    cur = c->super_name();
  }
  return nullptr;
}

// The class that declares static `field`, searched from `class_fqn` up its
// superclasses as Java resolves a static field (#765): a class compiled
// against `Track.CAMMODE_CHASE` still reads it once it moved to TrackScene.
// A value the host stored under `class_fqn` itself stays there. Only a read
// may load a superclass: the host sets statics (Config, GameLogic) before the
// packs are open, and loading the class then would evaluate its resource
// initializers too early.
std::string Jvm::static_owner(const std::string& class_fqn, const std::string& field,
                              bool may_load) {
  if (class_fqn.empty()) return class_fqn;
  if (const auto cit = statics_.find(class_fqn);
      cit != statics_.end() && cit->second.find(field) != cit->second.end())
    return class_fqn;
  std::string cur = class_fqn;
  for (int depth = 0; depth < 48 && !cur.empty(); ++depth) {
    const TufaClass* c = find_class(cur);
    if (!c && may_load) {
      load_class(cur);
      c = find_class(cur);
    }
    if (!c) break;
    for (const auto& sf : c->static_fields)
      if (c->utf8(sf.name) == field) return cur;
    std::string next = c->super_name();
    if (next.empty() || next == cur) break;
    cur = std::move(next);
  }
  return class_fqn;
}

Value Jvm::get_static(const std::string& class_ref, const std::string& field) {
  // operator[] would insert a Void and hide the real initializer. Racer.RID_FEJ
  // is only seeded when the class loads; the portrait dialog reads it first.
  if (!class_ref.empty() && !find_class(class_ref)) load_class(class_ref);
  const std::string class_fqn = static_owner(class_ref, field, true);
  auto cit = statics_.find(class_fqn);
  if (cit == statics_.end()) return Value::make_void();
  auto fit = cit->second.find(field);
  if (fit == cit->second.end()) return Value::make_void();
  if (fit->second.tag == ValueTag::Int && (fit->second.v.i & 0xffff0000) == 0) {
    const auto owner = static_rids_.find(class_fqn);
    if (owner != static_rids_.end()) {
      const auto metadata = owner->second.find(field);
      if (metadata != owner->second.end()) for (const auto& rid : metadata->second) {
        if (static_cast<uint32_t>(fit->second.v.i) == rid.id)
          fit->second = Value::make_int(static_cast<int32_t>(rpk_resolve_resource(rid.pack, rid.id)));
      }
    }
  }
  return fit->second;
}

void Jvm::set_static(const std::string& class_fqn, const std::string& field,
                     Value v) {
  statics_[static_owner(class_fqn, field, false)][field] = v;
}

Object* Jvm::tree_new(const std::string& class_fqn) {
  return new_object(class_fqn);
}

Value Jvm::tree_call(const std::string& class_fqn, const std::string& method,
                     const std::string& jni_sig, Object* self,
                     const std::vector<Value>& args, bool is_static) {
  if (is_static || !self) return invoke(class_fqn, method, jni_sig, args, is_static);
  return invoke_typed(class_fqn, method, jni_sig, self, args, false);
}

Value Jvm::tree_call_by_name(const std::string& class_fqn,
                             const std::string& method,
                             const std::vector<Value>& args,
                             bool prefer_static) {
  return invoke_by_name(class_fqn, method, args, prefer_static);
}

Value Jvm::tree_get_static(const std::string& class_fqn,
                           const std::string& field) {
  return get_static(class_fqn, field);
}

void Jvm::tree_set_static(const std::string& class_fqn,
                          const std::string& field, Value v) {
  set_static(class_fqn, field, v);
}

Object* Jvm::tree_new_string(const std::string& utf8) {
  return new_string(utf8);
}

// With no reference arguments the overload score depends only on the
// argument tags. The leading 1 preserves arity, even for all-int lists.
static uint32_t numeric_signature(const std::vector<Value>& args, bool prefer_static) {
  if (args.size() > 30) return 0;
  uint32_t key = 2u | uint32_t(prefer_static);
  for (const Value& v : args) {
    if (v.tag != ValueTag::Int && v.tag != ValueTag::Float) return 0;
    key = (key << 1) | uint32_t(v.tag == ValueTag::Float);
  }
  return key;
}

Value Jvm::invoke_by_name(const std::string& class_fqn,
                          const std::string& method,
                          const std::vector<Value>& args, bool prefer_static) {
  GcCallScope gc_scope(gc_call_depth_);
  std::optional<RootScope> roots;
  if(script_thread_active(*this))roots.emplace(*this,[&](const GcRootVisitor& visit){
    for(const auto& v:args)if(v.tag==ValueTag::Obj)visit(v.v.o);
  });
  const TufaClass* cls = find_class(class_fqn);
  if (!cls) {
    load_class(class_fqn);
    cls = find_class(class_fqn);
  }
  if (!cls) {
    if (!prefer_static && !args.empty() && args[0].tag == ValueTag::Obj &&
        args[0].v.o && args[0].v.o->is_array) {
      std::vector<Value> rest(args.begin() + 1, args.end());
      Value hit = array_call(args[0].v.o, method, rest);
      if (hit.tag != ValueTag::Void || method == "elementAt" ||
          method == "size" || method == "get" || method == "length")
        return hit;
    }
    std::fprintf(stderr, "[jvm] invoke_by_name: class %s\n", class_fqn.c_str());
    return Value::make_void();
  }
  // Instance args include receiver at [0].
  const bool has_self = !prefer_static && !args.empty() && args.front().tag == ValueTag::Obj;
  Object* self = has_self ? args.front().v.o : nullptr;
  const std::vector<Value> call_args(args.begin() + int(has_self), args.end());
  const int argc = static_cast<int>(call_args.size());
  const bool is_static = prefer_static;

  // Soft: resolve most-specific method first. Superclass host leaves must not
  // shadow a subclass Java override (Dialog.show void0 ≠ MainMenuDialog.show).
  std::string owner;
  const TufaClass* owner_cls = nullptr;
  const TufaMember* m = nullptr;
  const uint32_t signature = numeric_signature(call_args, is_static);
  if (signature) {
    const auto it = numeric_calls_.find(method);
    if (it != numeric_calls_.end() && it->second.signature == signature &&
        it->second.receiver_class == class_fqn) {
      // Copy the result out before any recursive invocation or class load.
      owner = it->second.owner;
      owner_cls = it->second.declaring;
      m = it->second.member;
    }
  }
  if (!m) {
    const auto definitions = by_name_.size();
    bool complete = true;
    owner = class_fqn;
    owner_cls = cls;
    int best_score = -100000;
    m = find_method_by_name(*cls, method, argc, is_static, &call_args, &best_score);
    if (method != "<init>" || !m) {
      std::string cur = cls->super_name();
      for (int depth = 0; depth < 48 && !cur.empty(); ++depth) {
        const TufaClass* c = find_class(cur);
        if (!c && load_class(cur)) c = find_class(cur);
        if (!c) { complete = false; break; }
        int score = -100000;
        const auto* candidate = find_method_by_name(*c, method, argc, is_static, &call_args, &score);
        if (candidate && (!m || score > best_score)) {
          m = candidate;
          best_score = score;
          owner = cur;
          owner_cls = c;
          // Invictus inherits resource constructors. Choose the nearest one.
          if (method == "<init>") break;
        }
        cur = c->super_name();
      }
    }
    if (signature && m && complete && by_name_.size() == definitions)
      numeric_calls_.insert_or_assign(method, NumericCall{class_fqn, owner, owner_cls, m, signature});
  }
  if (!m) {
    if (method == "<init>") return Value::make_void();
    // Dialog.show calls osd.create*; a bare name resolves on the dialog
    // class and misses. The methods live on java.render.Osd.
    const bool osd_build =
        method == "createMenu" || method == "createButton" ||
        method == "createText" || method == "createRectangle" ||
        method == "createHeader" || method == "createHotkey" ||
        method == "createBG" || method == "createTextBox" ||
        method == "createStringInput" || method == "endGroup" ||
        method == "hideGroup" || method == "showGroup" ||
        method == "beginGroup";
    if (osd_build && class_fqn != "java.render.Osd") {
      Object* osd = nullptr;
      auto take_osd = [](Object* o) {
        if (!o) return false;
        const std::string& n = o->class_name;
        return n.size() >= 4 && n.compare(n.size() - 4, 4, ".Osd") == 0;
      };
      if (take_osd(self)) osd = self;
      if (!osd && self) {
        auto it = self->fields.find("osd");
        if (it != self->fields.end() && it->second.tag == ValueTag::Obj &&
            take_osd(it->second.v.o))
          osd = it->second.v.o;
      }
      if (!osd) {
        for (const Value& a : call_args) {
          if (a.tag == ValueTag::Obj && take_osd(a.v.o)) {
            osd = a.v.o;
            break;
          }
        }
      }
      if (osd) {
        std::vector<Value> again = call_args;
        again.insert(again.begin(), Value::make_obj(osd));
        return invoke_by_name(osd->class_name, method, again, false);
      }
    }
    std::fprintf(stderr, "[jvm] invoke_by_name miss %s.%s argc=%d\n",
                 class_fqn.c_str(), method.c_str(), argc);
    return Value::make_void();
  }
  const auto& jni = owner_cls->utf8(m->descriptor);
  const bool empty_tree =
      m->tree == kTufaNone || m->tree >= owner_cls->trees.size() ||
      owner_cls->trees[m->tree].empty();
  const bool is_native = (m->flags & kNativeFlag) != 0;

  // Host leaf on declaring class (GameLogic.changeActiveSection, WIP Osd.*).
  if (const auto* fn = find_native(owner, method, jni)) return (*fn)(self, call_args);

  if (is_native || empty_tree) {
    if(empty_tree&&!is_native)return empty_method_result(jni);
    if (method == "<init>") return Value::make_void();
    if (halt_on_unbound_ && is_native) halt_unbound(owner, method, jni);
    std::fprintf(stderr,
                 "[jvm] native/empty TREE without host binding %s.%s %s "
                 "(from %s)\n",
                 owner.c_str(), method.c_str(), jni.c_str(), class_fqn.c_str());
    return Value::make_void();
  }

  // Outermost LoadingScreen.show only. show() / show(pic) / show(dialog)
  // nest; one present keeps Loading.dds up while the click handler continues.
  static int loading_show_depth = 0;
  const bool loading_show =
      method == "show" && owner == "java.render.LoadingScreen";
  struct LoadingShowGuard {
    bool on;
    int* depth;
    ~LoadingShowGuard() {
      if (on) --*depth;
    }
  };
  if (loading_show) ++loading_show_depth;
  LoadingShowGuard loading_guard{loading_show, &loading_show_depth};
  if (loading_show && loading_show_depth == 1) host_loading_present();

  if (invoke_depth_ > 64) {
    static int logged = 0;
    if (logged < 3) {
      ++logged;
      std::fprintf(stderr, "[jvm] invoke depth exceeded %s.%s\n",
                   owner.c_str(), method.c_str());
    }
    return Value::make_void();
  }
  SceneTransitionScope transition(jni == "(Ljava.game.GameState;)V" &&
      (method == "exit" || (method == "changeActiveSection" && owner == "java.game.GameLogic")));
  ScriptFrameScope frame_scope(owner, method, self, call_args);
  ++invoke_depth_;
  TreeEvalResult tr;
  try {
    tr = tree_eval(this, *owner_cls, *m, self, call_args);
  } catch (const std::exception& e) {
    --invoke_depth_;
    if (halt_on_unbound_ && !unbound_.empty()) {
      if (invoke_depth_ > 0) throw;
      return Value::make_void();
    }
    std::fprintf(stderr, "[jvm] TREE exception %s.%s: %s\n", owner.c_str(),
                 method.c_str(), e.what());
    return Value::make_void();
  }
  --invoke_depth_;
  if (!tr.ok) {
    std::fprintf(stderr, "[jvm] TREE fail %s\n", tr.error.c_str());
    std::fflush(stderr);
    if (halt_on_unbound_) {
      if (unbound_.empty()) unbound_ = std::string("TREE ") + tr.error;
      if (invoke_depth_ > 0) throw std::runtime_error(unbound_);
    }
    return Value::make_void();
  }
  return declared_return(tr.value, owner_cls->utf8(m->descriptor));
}

Value Jvm::invoke(const std::string& class_fqn, const std::string& method,
                  const std::string& jni_sig, const std::vector<Value>& args,
                  bool is_static) {
  const bool has_self = !is_static && !args.empty() && args.front().tag == ValueTag::Obj;
  Object* self = has_self ? args.front().v.o : nullptr;
  const std::vector<Value> call_args(args.begin() + int(has_self), args.end());
  return invoke_typed(class_fqn, method, jni_sig, self, call_args, is_static);
}

Value Jvm::invoke_typed(const std::string& class_fqn, const std::string& method,
                        const std::string& jni_sig, Object* self,
                        const std::vector<Value>& call_args, bool is_static) {
  GcCallScope gc_scope(gc_call_depth_);
  std::optional<RootScope> roots;
  if(script_thread_active(*this))roots.emplace(*this,[&](const GcRootVisitor& visit){
    visit(self);for(const auto& v:call_args)if(v.tag==ValueTag::Obj)visit(v.v.o);
  });
  const TufaClass* cls = find_class(class_fqn);
  if (!cls) {
    load_class(class_fqn);
    cls = find_class(class_fqn);
  }
  if (!cls) {
    if (self && self->is_array) {
      Value hit = array_call(self, method, call_args);
      if (hit.tag != ValueTag::Void || method == "elementAt" ||
          method == "size" || method == "get" || method == "length")
        return hit;
    }
    std::fprintf(stderr, "[jvm] invoke: class not loaded %s\n",
                 class_fqn.c_str());
    return Value::make_void();
  }

  // Soft PE: resolve most-specific method, then native vs TREE on that owner.
  // Never let a superclass host leaf (Dialog.show) shadow a subclass override.
  std::string owner;
  const TufaClass* owner_cls = nullptr;
  const TufaMember* m = nullptr;
  if (const auto it = typed_calls_.find(method);
      it != typed_calls_.end() && it->second.receiver_class == class_fqn &&
      it->second.descriptor == jni_sig && it->second.is_static == is_static) {
    owner = it->second.owner;
    owner_cls = it->second.declaring;
    m = it->second.member;
  } else {
    const auto definitions = by_name_.size();
    m = find_method_inherited(class_fqn, method, jni_sig, is_static, &owner);
    if (m) {
      owner_cls = find_class(owner);
      if (owner_cls && by_name_.size() == definitions)
        typed_calls_.insert_or_assign(method, TypedCall{class_fqn, owner, jni_sig, owner_cls, m, is_static});
    }
  }
  if (!m) {
    std::fprintf(stderr, "[jvm] invoke miss %s.%s %s\n", class_fqn.c_str(),
                 method.c_str(), jni_sig.c_str());
    return Value::make_void();
  }
  if (!owner_cls) owner_cls = cls;

  const bool empty_tree =
      m->tree == kTufaNone || m->tree >= owner_cls->trees.size() ||
      owner_cls->trees[m->tree].empty();
  const bool is_native = (m->flags & kNativeFlag) != 0;

  if (const auto* fn = find_native(owner, method, jni_sig)) return (*fn)(self, call_args);
  if (is_native || empty_tree) {
    if(empty_tree&&!is_native)return empty_method_result(jni_sig);
    if (halt_on_unbound_ && is_native) halt_unbound(owner, method, jni_sig);
    std::fprintf(stderr,
                 "[jvm] native/empty TREE without host binding %s.%s %s "
                 "(from %s)\n",
                 owner.c_str(), method.c_str(), jni_sig.c_str(),
                 class_fqn.c_str());
    return Value::make_void();
  }

  if (invoke_depth_ > 64) {
    static int logged = 0;
    if (logged < 3) {
      ++logged;
      std::fprintf(stderr, "[jvm] invoke depth exceeded %s.%s\n",
                   class_fqn.c_str(), method.c_str());
    }
    return Value::make_void();
  }
  SceneTransitionScope transition(jni_sig == "(Ljava.game.GameState;)V" &&
      (method == "exit" || (method == "changeActiveSection" && owner == "java.game.GameLogic")));
  ScriptFrameScope frame_scope(owner, method, self, call_args);
  ++invoke_depth_;
  TreeEvalResult tr;
  try {
    tr = tree_eval(this, *owner_cls, *m, self, call_args);
  } catch (const std::exception& e) {
    --invoke_depth_;
    if (halt_on_unbound_ && !unbound_.empty()) {
      if (invoke_depth_ > 0) throw;
      return Value::make_void();
    }
    std::fprintf(stderr, "[jvm] TREE exception %s.%s: %s\n", owner.c_str(),
                 method.c_str(), e.what());
    std::fflush(stderr);
    return Value::make_void();
  }
  --invoke_depth_;
  if (!tr.ok) {
    std::fprintf(stderr, "[jvm] TREE fail %s\n", tr.error.c_str());
    std::fflush(stderr);
    if (halt_on_unbound_) {
      if (unbound_.empty()) unbound_ = std::string("TREE ") + tr.error;
      if (invoke_depth_ > 0) throw std::runtime_error(unbound_);
    }
    return Value::make_void();
  }
  return declared_return(tr.value, owner_cls->utf8(m->descriptor));
}

}  // namespace slrr

