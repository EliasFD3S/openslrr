#pragma once

#include <atomic>
#include <type_traits>

namespace slrr {

#ifdef __cpp_lib_atomic_ref
template <class T>
using AtomicRef = std::atomic_ref<T>;
#else
// libc++ 18 lacks atomic_ref. Use Clang's atomic operations on the same
// naturally aligned integer fields without changing the layout of heap
// objects, scene records or the collector's flat pointer table.
static_assert(static_cast<int>(std::memory_order_relaxed) == __ATOMIC_RELAXED);
static_assert(static_cast<int>(std::memory_order_acquire) == __ATOMIC_ACQUIRE);
static_assert(static_cast<int>(std::memory_order_release) == __ATOMIC_RELEASE);

template <class T>
class AtomicRef {
  static_assert(std::is_integral_v<T> && __atomic_always_lock_free(sizeof(T), nullptr));

 public:
  explicit AtomicRef(T& value) noexcept : value_(value) {}
  T load(std::memory_order order) const noexcept {
    return __atomic_load_n(&value_, static_cast<int>(order));
  }
  void store(T value, std::memory_order order) const noexcept {
    __atomic_store_n(&value_, value, static_cast<int>(order));
  }
  T exchange(T value, std::memory_order order) const noexcept {
    return __atomic_exchange_n(&value_, value, static_cast<int>(order));
  }

 private:
  T& value_;
};
#endif

}  // namespace slrr
