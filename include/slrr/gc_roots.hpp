#pragma once
#include <cstddef>
#include <functional>

namespace slrr {
// Native registries can contain non-Java keys. The collector checks heap
// membership before following any address supplied by a provider.
using GcRootVisitor = std::function<void(const void*)>;
using GcRootProvider = std::function<void(const GcRootVisitor&)>;
// A large registry split into shards (shard < shards). A collection calls
// every shard once, possibly at the same time on different threads, so a
// shard must only read (#740).
using GcRootShards =
    std::function<void(size_t shard, size_t shards, const GcRootVisitor&)>;
void gameref_visit_gc_roots(const GcRootVisitor& visit);
void gameref_visit_gc_roots_shard(size_t shard, size_t shards,
                                  const GcRootVisitor& visit);
void part_visit_gc_roots(const GcRootVisitor& visit);
void part_visit_gc_roots_shard(size_t shard, size_t shards,
                               const GcRootVisitor& visit);
void osd_visit_gc_roots(const GcRootVisitor& visit);
void font_visit_gc_roots(const GcRootVisitor& visit);
void mainloop_visit_gc_roots(const GcRootVisitor& visit);
void dyno_visit_gc_roots(const GcRootVisitor& visit);
void scene_visit_gc_roots(const GcRootVisitor& visit);
}
