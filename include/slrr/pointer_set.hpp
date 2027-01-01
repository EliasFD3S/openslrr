#pragma once

#include "slrr/atomic_ref.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace slrr {

// Open-addressing set of addresses for the collector's membership index.
// One flat array (no node per entry) keeps the per-pointer check made for
// every traced reference to a hash and a few adjacent loads.
class PointerSet {
public:
  bool contains(const void *p) const {
    const uintptr_t key = reinterpret_cast<uintptr_t>(p);
    if (key <= kTombstone || slots_.empty())
      return false;
    for (size_t i = slot(key);; i = (i + 1) & mask_) {
      const uintptr_t s = slots_[i];
      if (s == key)
        return true;
      if (s == kEmpty)
        return false;
    }
  }
  void insert(const void *p) {
    const uintptr_t key = reinterpret_cast<uintptr_t>(p);
    if (key <= kTombstone)
      return;
    if ((size_ + tombstones_ + 1) * 4 > slots_.size() * 3)
      rehash(size_ + 1);
    size_t reuse = SIZE_MAX;
    for (size_t i = slot(key);; i = (i + 1) & mask_) {
      const uintptr_t s = slots_[i];
      if (s == key)
        return;
      if (s == kTombstone && reuse == SIZE_MAX)
        reuse = i;
      if (s == kEmpty) {
        if (reuse != SIZE_MAX) {
          i = reuse;
          --tombstones_;
        }
        slots_[i] = key;
        ++size_;
        return;
      }
    }
  }
  void erase(const void *p) {
    const uintptr_t key = reinterpret_cast<uintptr_t>(p);
    if (key <= kTombstone || slots_.empty())
      return;
    for (size_t i = slot(key);; i = (i + 1) & mask_) {
      const uintptr_t s = slots_[i];
      if (s == kEmpty)
        return;
      if (s == key) {
        slots_[i] = kTombstone;
        --size_;
        ++tombstones_;
        return;
      }
    }
  }
  // Erase from several threads at once (the parallel sweep, #740): each
  // thread erases its own keys and nothing inserts meanwhile. A probe that
  // meets a slot another thread turns into a tombstone keeps probing, as it
  // would have past that key. Call finish_shared_erase with the total after.
  bool erase_shared(const void *p) {
    const uintptr_t key = reinterpret_cast<uintptr_t>(p);
    if (key <= kTombstone || slots_.empty())
      return false;
    for (size_t i = slot(key);; i = (i + 1) & mask_) {
      AtomicRef<uintptr_t> s(slots_[i]);
      const uintptr_t v = s.load(std::memory_order_relaxed);
      if (v == kEmpty)
        return false;
      if (v == key) {
        s.store(kTombstone, std::memory_order_relaxed);
        return true;
      }
    }
  }
  void finish_shared_erase(size_t erased) {
    size_ -= erased;
    tombstones_ += erased;
  }
  size_t size() const { return size_; }

private:
  static constexpr uintptr_t kEmpty = 0, kTombstone = 1;
  size_t slot(uintptr_t key) const {
    // Heap addresses share low alignment bits; mix before masking.
    uint64_t h = static_cast<uint64_t>(key >> 4) * 0x9E3779B97F4A7C15ull;
    return static_cast<size_t>(h >> 32) & mask_;
  }
  void rehash(size_t needed) {
    size_t capacity = 64;
    while (capacity * 3 < needed * 4 * 2)
      capacity *= 2;
    // Tombstone-heavy tables are rebuilt at the same size instead of growing.
    if (capacity < slots_.size())
      capacity = slots_.size();
    std::vector<uintptr_t> old;
    old.swap(slots_);
    slots_.assign(capacity, kEmpty);
    mask_ = capacity - 1;
    size_ = tombstones_ = 0;
    for (const uintptr_t key : old)
      if (key > kTombstone)
        insert(reinterpret_cast<const void *>(key));
  }
  std::vector<uintptr_t> slots_;
  size_t mask_ = 0, size_ = 0, tombstones_ = 0;
};

} // namespace slrr
