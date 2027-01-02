#pragma once

#include "slrr/types.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace slrr {

// Mirrors stock JVM_RegisterNative: class + method + JNI-like signature.
// Fail-closed: missing natives throw (no silent success).
using NativeFn = std::function<Value(Object* self, const std::vector<Value>& args)>;

class NativeRegistry {
 public:
  void register_method(const std::string& class_fqn, const std::string& method,
                       const std::string& java_sig, NativeFn fn);

  bool has(const std::string& class_fqn, const std::string& method,
           const std::string& java_sig) const;
  // A registration stays put for the registry's lifetime. Resolve once
  // for an immediate call, including the omitted-void descriptor alias.
  const NativeFn* find(const std::string& class_fqn, const std::string& method,
                       const std::string& java_sig) const;

  Value invoke(const std::string& class_fqn, const std::string& method,
               const std::string& java_sig, Object* self,
               const std::vector<Value>& args) const;

  std::vector<std::string> signatures() const;
  // Registrations are append-only; failed duplicate registration changes none.
  size_t method_count() const { return method_count_; }

 private:
  static std::string key(const std::string& class_fqn, const std::string& method,
                         const std::string& java_sig);
  struct Binding {
    std::string descriptor;
    NativeFn fn;
  };
  // Script-only classes miss on the first lookup. Nodes remain stable
  // when later registrations rehash either table.
  using Methods = std::unordered_multimap<std::string, Binding>;
  std::unordered_map<std::string, Methods> classes_;
  size_t method_count_ = 0;
};

}  // namespace slrr
