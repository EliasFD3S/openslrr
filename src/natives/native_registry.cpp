#include "slrr/native_registry.hpp"

#include <stdexcept>
#include <string_view>
#include <utility>

namespace slrr {
namespace {

// Only the omitted void return is an alias; keep exact registrations first.
bool omitted_void(std::string_view a, std::string_view b) {
  if (a.size() > b.size()) std::swap(a, b);
  return a.size() >= 2 && a.front() == '(' && b.size() == a.size() + 1 && b.back() == 'V' &&
         a.find(')') == a.size() - 1 && b.substr(0, a.size()) == a;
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
  auto& methods = classes_[class_fqn];
  const auto [first, last] = methods.equal_range(method);
  for (auto it = first; it != last; ++it)
    if (it->second.descriptor == java_sig)
      throw std::runtime_error("Native already registered: " + key(class_fqn, method, java_sig));
  methods.emplace(method, Binding{java_sig, std::move(fn)});
  ++method_count_;
}

bool NativeRegistry::has(const std::string& class_fqn, const std::string& method,
                         const std::string& java_sig) const {
  return find(class_fqn, method, java_sig) != nullptr;
}

const NativeFn* NativeRegistry::find(const std::string& class_fqn, const std::string& method,
                                      const std::string& java_sig) const {
  const auto owner = classes_.find(class_fqn);
  if (owner == classes_.end()) return nullptr;
  const auto [first, last] = owner->second.equal_range(method);
  const NativeFn* alias = nullptr;
  for (auto it = first; it != last; ++it) {
    const auto& binding = it->second;
    if (binding.descriptor == java_sig) return &binding.fn;
    if (omitted_void(binding.descriptor, java_sig)) alias = &binding.fn;
  }
  return alias;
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
  out.reserve(method_count_);
  for (const auto& [owner, methods] : classes_)
    for (const auto& [name, binding] : methods)
      out.push_back(key(owner, name, binding.descriptor));
  return out;
}

}  // namespace slrr
