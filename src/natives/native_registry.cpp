#include "slrr/native_registry.hpp"

#include <stdexcept>

namespace slrr {
namespace {

// Only the omitted void return is an alias; keep exact registrations first.
std::string alternate_descriptor(const std::string& sig) {
  if (sig.empty() || sig.front() != '(') return {};
  const auto rp = sig.find(')');
  if (rp == std::string::npos) return {};
  if (rp + 1 == sig.size()) return sig + "V";
  if (rp + 2 == sig.size() && sig.back() == 'V') return sig.substr(0, rp + 1);
  return {};
}

}  // namespace

std::string NativeRegistry::key(const std::string& class_fqn,
                                const std::string& method,
                                const std::string& java_sig) {
  std::string result;
  result.reserve(class_fqn.size() + method.size() + java_sig.size() + 2);
  result.append(class_fqn).append("#").append(method).append("#").append(java_sig);
  return result;
}

void NativeRegistry::register_method(const std::string& class_fqn,
                                     const std::string& method,
                                     const std::string& java_sig, NativeFn fn) {
  const std::string k = key(class_fqn, method, java_sig);
  if (methods_.count(k))
    throw std::runtime_error("Native already registered: " + k);
  methods_.emplace(k, std::move(fn));
}

bool NativeRegistry::has(const std::string& class_fqn, const std::string& method,
                         const std::string& java_sig) const {
  return find(class_fqn, method, java_sig) != nullptr;
}

const NativeFn* NativeRegistry::find(const std::string& class_fqn, const std::string& method,
                                      const std::string& java_sig) const {
  auto it = methods_.find(key(class_fqn, method, java_sig));
  if (it == methods_.end()) {
    const auto alternate = alternate_descriptor(java_sig);
    if (!alternate.empty()) it = methods_.find(key(class_fqn, method, alternate));
  }
  return it == methods_.end() ? nullptr : &it->second;
}

Value NativeRegistry::invoke(const std::string& class_fqn,
                             const std::string& method,
                             const std::string& java_sig, Object* self,
                             const std::vector<Value>& args) const {
  if (const auto* fn = find(class_fqn, method, java_sig)) return (*fn)(self, args);
  throw std::runtime_error("Missing native: " + key(class_fqn, method, java_sig));
}

std::vector<std::string> NativeRegistry::signatures() const {
  std::vector<std::string> out;
  out.reserve(methods_.size());
  for (const auto& kv : methods_) out.push_back(kv.first);
  return out;
}

}  // namespace slrr
