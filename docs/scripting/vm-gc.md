# VM garbage collection

The C++ host owns TUFA/TREE objects through `Jvm::heap_`. It now uses a
non-moving mark/sweep collector. This is an implementation for this VM,
not a claim that the original executable used this exact algorithm.

## Native contract

- `System.gc()I` queues a collection and returns -1 while pending. After
  the host safe point, a subsequent call reports the number freed.
- `Object.disableGC()` pins the receiver and its reachable graph.
  `enableGC()` clears that protection. Both are idempotent, not counters.
- Unreachable objects with a finalizer are finalized once before reclamation.
  A finalized object stays alive, with everything it reaches, until the next
  collection, which frees it if it is still unreachable (#740); this is what
  makes resurrection safe. New allocations made by finalization survive the
  current cycle.
- `System.runFinalization()` returns zero, matching the reference native.
- `Object.hashCode()` has a stable per-allocation identity. `Object.toString()`
  returns its class and identity. `String.finalize()` clears its payload.

## Safe point and roots

Collection runs after an outer host frame, never inside a Java/native call,
object construction, nested modal pump or another collection. Explicit calls
are deferred. Allocation pressure also requests collection (initial threshold:
8192 new objects; it grows with the surviving heap).

Sweeping removes an unreachable object from the heap, the membership index and
the native forget hooks (OSD, fonts, input) at once, then queues it for
destruction. Each later safe point without a collection destroys queued objects
for up to `Jvm::kGcReleaseBudgetMs` (0.5 ms), so a single frame never pays every
field-map and string destructor. `Jvm::release_garbage(-1)` drains the queue;
`heap_size()` already excludes queued objects. See "Collection pauses (#621)".

Roots include class statics and pinned objects, plus explicit providers for
scene handles, installed/inventory part records, UI widgets/text/fonts, open
files, monitors, active sections, mechanic state, hover callbacks,
notifications, callback registrations and live script threads. Dyno sessions
are weak native payloads: only an in-flight calculation temporarily roots its
receiver. Finalization removes the session; world reinitialization clears the
registry. See `src/physics/dyno_model.cpp`.
Suspended cooperative stacks retain scoped roots for TREE locals/operands,
pending receivers and arrays, invocation arguments, and constructed objects.
The scheduler saves/restores VM call-depth state when switching contexts; a
quiescent host safe point can collect while other stacks are suspended. Object fields and array slots are traced recursively, including
cycles. Native addresses are checked against the managed heap before use.

Native ownership is deliberately conservative: an object retained by a native
registry stays alive until that registry releases it. The collector does not
automatically evict graphics caches or replace missing resource destruction.
New native systems retaining Java pointers must register a root provider.
Providers run on the GC's worker threads while the host waits (#740): they
only read their registry and call `visit`. A large registry registers a
sharded provider (`Jvm::add_gc_root_shards`), whose shards run at once.

`--probe-gc --root ..\game` is a headless diagnostic for cycles, static/native
roots, arrays, pin/unpin semantics, finalizer resurrection, reentrant deferral,
explicit requests and allocation pressure. `[gc]` lines report reclamation
and the pause split into `roots`, `trace`, `finalize` and `sweep` milliseconds.
It does not start the game or open a window. Setting `SLRR_GC_STATS=1` adds
`[gc-stats]` lines per collection: finalizer count and time per class, and the
25 most freed classes and string payloads.

## Collection costs and finalizer lookup (#110)

The VM maintains a weak address-membership index as objects are allocated and
swept. It is not a root provider: membership alone never keeps an object alive.
A native address must pass that index before the collector reads any Object
field; stack/foreign and no-longer-managed pointers are ignored without dereference.

Marking uses a uint64 epoch on each Object. Each root trace advances the epoch;
only the first visit queues an object. Since #740 the marking from the
finalized objects keeps the same epoch (there is no resurrection trace). On epoch wrap, stamps are reset before reuse. The collector
no longer builds whole-heap managed/marked hash sets or copies the heap into a
pointer snapshot: finalizer discovery walks a fixed prefix of the owning vector.
Class loading may append allocations, but collection cannot recursively sweep.

Finalizer eligibility (including a negative result) is cached per class name.
A newly loaded class, game-root/classpath change, or new native registration
invalidates the cache. Native registrations are append-only, so their count is
a version token. Arrays are descriptors rather than finalizable classes. Empty
owners are never passed through short-name class/native searches. Eligible
objects still invoke their normal finalizer once; String native-payload cleanup
continues to use its C++ destructor, preserving other finalizers' String inputs.
`[gc]` reports the number of eligibility cache misses as finalizer_lookups.

This trades two temporary per-collection hash sets for an epoch field and a
persistent membership index whose bucket capacity follows the VM's high-water
allocation count. Index insertion/removal adds work to allocation/sweep; it does
not transfer VM or finalization work to another thread. Safe points, roots,
requests, pinning, resurrection and allocation thresholds keep their contracts.

Validation: `gc_runtime` checks cycles, arrays, pinning, explicit scoped roots,
foreign/stale addresses, inherited native and scripted finalizers, preserved
String inputs, resurrection, finalizer allocations, reentrant deferral, cache
reuse/invalidation and cooperative suspended-stack roots. The existing
`--probe-gc` and class-lifetime regressions also pass. A 60,000 mixed-object
benchmark measured collection at 168-171ms before and about 11ms after, with
allocation about 23ms before and 26-29ms after. These are fixture measurements,
not a promised gameplay FPS gain. See assets/validation/gc-lookup-epochs.txt.

Since #621 the membership index is `slrr::PointerSet`
(`include/slrr/pointer_set.hpp`): one open-addressing array with tombstones
instead of a node-based `unordered_set`. Its capacity still follows the
high-water allocation count.

## Collection pauses (#621)

Career Valo City (save `e-1`, recorded drive) collected about every 12 s, freeing
~11,000 of ~35,000 objects. Each pause stalled one frame for 40-350 ms. The
per-phase split shows the collector itself was cheap: roots ~2 ms, trace ~3-4 ms,
sweep ~2-5 ms. Finalizers took 90-97 % of the pause: ~1,000-1,700 objects per
cycle (`RenderRef`, `Part`, `GameRef`), each ~200 us.

Those finalizers are script methods (`ResourceRef.finalize` calls
`deleteNative`, `RenderRef.finalize` calls `destroy`) that end in
`gameref_remove`. It scanned every GameRef node to drop aliases and orphan
children, and `character_forget` scanned every character, bone link and
animation. Both now use indexes, so a finalizer costs ~5 us, mostly the script
invocation itself:

- `g_aliases` in `src/resources/gameref.cpp` maps a canonical key to the handles
  bound to it by `gameref_bind_alias`, the only writer of `binding`. Code that
  clears `binding` elsewhere leaves stale entries; removal checks each candidate,
  and binding prunes the list when it reaches a power of two.
- Orphaned children come from the node's own `children` list:
  `gameref_set_parent` is the only writer of `parent` and keeps that list in step.
- `g_link_children` in `src/resources/character.cpp` maps a bone-link parent to
  its children with the same stale-tolerant rule. A character's animation is
  found through `g_animations`, which `character_bind_animation` writes together
  with `Character::animation`.

Destruction of swept objects moved to later safe points (see "Safe point and
roots"). The fixture of 60,000 objects now collects in 2.2-2.9 ms; the 7-7.6 ms
of destructors run at 0.5 ms per frame afterwards.

Measured on main without the #620 traffic changes, same build tree, back to
back: pauses went from 38-348 ms to 11-17 ms (roots ~1.8, trace ~2.8,
finalize 5-11, sweep ~0.9). The seconds containing a collection now have worst
frames of 35-72 ms, the same as the seconds without one (traffic and
streaming spikes). Evidence: assets/validation/gc-pauses-621.txt.

Rule for native code: anything reached from a finalizer (`gameref_remove`,
`*_forget`, `*_destroy`) runs about a thousand times per collection. It must
not scan a whole registry per call; keep a reverse index instead.

Incremental or time-sliced marking was not pursued: tracing the 23,000 live
objects takes ~3 ms and incremental marking would need write barriers in the
TREE interpreter. The garbage itself comes from scripts. Position natives return
a fresh `Vector3`/`Ypr` per call as Java requires; `Part` field initialisers
allocate their literal strings for each part; traffic sends `car_add`/`car_rem`
command strings. Interning string literals would remove some of it, but natives
may write into a String's payload (text input widgets), so a shared literal
could be corrupted.

## Pause phases after #621 (#670)

With the #621 indexes a career collection pauses 9-11 ms (about 37,000
objects before, 25,000 alive, 12,000 freed, 100-400 finalized). Marking runs
twice: once before the finalizers and once after them, because a finalizer may
resurrect an object, change native roots or allocate. Each pass costs roots
~1.9 ms (GameRef nodes 1.25-1.5 ms, part records 0.5-0.7 ms, pinned scan
0.2-0.5 ms) and trace ~2.5 ms for 25,000 objects. Finalizer discovery takes
0.4-0.6 ms, the finalizer calls 0.1-1.2 ms, the sweep 0.3-0.5 ms.

- `[gc]` and `Scripts/GC/Pause/...` report roots and trace over both passes;
  `finalize` is only the finalizer calls and `discover` the eligibility walk.
  `SLRR_GC_STATS=1` adds `[gc-roots]` lines: each root provider per pass, and
  the parts of the boot provider (GameRef, part records, OSD, ...).
- The sweep drops hotkeys of swept objects in one pass over the hotkeys
  (`host_input_forget_dead`), not one pass per freed object. This halved it.
- Root providers skip null handles before the type-erased visit.

(Superseded by #740: the second trace is gone, see "Parallel marking (#740)".)
The second pass cannot be skipped or narrowed safely. Without write barriers
in the TREE interpreter and in natives, a finalizer can store an unmarked
object into a field of an object already marked, and only a fresh trace from
the roots finds it. Keeping every object marked by the first pass alive would
also be safe, but it changes which objects a collection frees and so the next
threshold and when later finalizers run; the frame-locked bench must stay
identical. Prefetching objects ahead of the trace gave no measurable gain.

One known gap remains from before: an object marked by the first pass that a
finalizer makes unreachable is swept by the second pass without running its
own finalizer. Measurements: assets/validation/gc-pause-670.txt.

## Parallel marking (#740)

Driving in Valo City showed small hitches on traffic cars, one per collection:
10.2-12.1 ms per collection on the career bench, with 17-66 ms outliers (the
first collection after the load, cold caches). At 144 fps that is one or two
dropped frames every ~7.5 s. Two serial marking passes made most of it, each
pass roots ~2 ms (GameRef nodes ~1.2 ms, part records ~0.5 ms: hash-map nodes
visited one cache miss at a time) and trace ~3 ms (~25,000 live objects whose
fields are node-based maps). The trigger is allocation pressure,
`max(8192, alive / 2)` new objects (~12,500 here); the bench allocates ~1,700
objects a second, hence a collection every ~7.5 s.

Fix, in two steps (`src/jvm/gc.cpp`): marking runs on the worker pool while
the host thread waits in `jobs_parallel_for` (`ParallelMarker`), and it runs
once per collection instead of twice.

- `min(jobs_concurrency(), 8)` tasks, or `SLRR_GC_THREADS=<n>` (1 keeps every
  phase on the host thread). Each task claims, in this order: a root source
  (a provider registered with `Jvm::add_gc_roots`, one of four shards per
  thread of a provider registered with `Jvm::add_gc_root_shards`, or the
  suspended stacks' scopes), a chunk of the statics list, a chunk of the heap
  to find pinned objects. Between claims it traces from its own stack. A task
  whose stack grows hands its oldest entries to a shared list that idle tasks
  take from; a task ends when that list is empty and no task is active.
- A visited address is checked against the membership index, then claimed
  with an atomic exchange of its mark stamp (`std::atomic_ref`), so each
  object is scanned once. Nothing else is written: no other thread writes VM
  objects or the providers' registries while the host waits.
- GameRef nodes (`src/resources/gameref.cpp:gameref_visit_gc_roots_shard`)
  and part records (`src/resources/part_runtime.cpp:part_visit_gc_roots_shard`)
  are split by hash bucket. Every root provider must only read and call
  `visit`; `osd_visit_gc_roots` also rebuilds its own `g_widget_gc_refs`,
  which only the sweep reads.
- Finalizer discovery filters the heap on the pool in ranges of 1,024 with a
  read-only lookup of the eligibility cache; the host then asks
  `needs_finalizer` for the kept objects in heap order, so finalizers run in
  the same order and class loading stays on the host.
- No second trace from the roots. An object whose finalizer runs stays
  alive, with everything it reaches, until the next collection, as a JVM
  keeps it F-reachable. A finalizer can only store what it can reach: its
  object's graph, objects already marked, and objects it allocates. So the
  collector marks, in the same epoch, from the objects class loading
  allocated during the collection and then from the objects to finalize
  (no root providers, no pinned scan), sweeps, and only then calls the
  finalizers. The next collection frees what is still unreachable; a
  finalizer still runs once. The next threshold leaves out what the marking
  from the finalized objects kept (`finalized_kept`), so collections come at
  the same allocation counts as before.
- This also closes the #670 gap: an object a finalizer makes unreachable is
  no longer swept without its own finalizer. On the bench this is detached
  `RenderRef` children of a finalized `GameRef`, whose registry entries were
  left keyed by a freed address: the frame-locked bench runs 1,055
  finalizers instead of 1,051.
- The sweep runs on the pool in ranges of 2,048: each range notes its dead
  slots, erases them from the membership index (`PointerSet::erase_shared`,
  relaxed atomic slot writes; the host fixes the counts afterwards) and lists
  the few objects the OSD and font registries know (`osd_may_forget`,
  `slrr_font_may_forget`, read-only). The host calls those forget hooks in
  heap order and compacts the heap from the notes, without reading the
  objects again. Destruction stays deferred to later safe points.
- A task that throws stops the others and the collection ends without
  sweeping, as an exception during serial marking did.
- `[gc] roots` ends when the last provider returned (the trace has already
  started), and `trace` is the rest of that marking plus the marking from the
  finalized objects. With `SLRR_GC_STATS=1`, `[gc-roots]` gives each source's
  own time.

Results on the career bench (`--bench-career save/carrer/e-1 --bench-map
ValoCity --bench-time 13 --seed 3 --weather scattered --replay-path
assets/validation/perf-baseline/drive.path --bench-realtime`, same build
tree, back to back, each run started when no other `slrr_host` was running,
collections after the city loaded). "Parallel, two passes" is the first step
alone:

| Profile | Build | Pause median | Pause worst | Worst frame, seconds with a collection (median) | Other seconds |
| --- | --- | --- | --- | --- | --- |
| all cores | main | 11.4 ms | 15.6 ms | 19.0 ms | 9.8 ms |
| all cores | parallel, two passes | 3.3 ms | 4.4 ms | 10.1 ms | 9.6 ms |
| all cores | #740 | 2.7 ms | 3.7 ms | 11.7 ms | 10.3 ms |
| e4 (4 E-cores) | main | 19.5 ms | 24.9 ms | 26.7 ms | 11.8 ms |
| e4 (4 E-cores) | parallel, two passes | 9.4 ms | 13.4 ms | 17.2 ms | 11.5 ms |
| e4 (4 E-cores) | #740 | 6.3 ms | 10.4 ms | 13.4 ms | 10.7 ms |

All cores, a collection now splits into roots ~1.3, trace ~0.3, discovery
~0.2, finalizer calls ~0.3 and sweep ~0.4 ms; on four E-cores roots ~3.4,
trace ~1.0, discovery ~0.7, finalizer calls ~0.5, sweep ~0.6 ms.

Equivalence:
- Parallel marking: a local build (not committed) re-ran the serial marking
  after each parallel pass and compared every heap object: 0 differences in
  38 passes (8 threads) and 40 passes (16 threads).
- Single marking: a local build (not committed) traced again from the roots
  after the finalizers and counted references from reachable objects to
  addresses no longer in the heap: 0 in 11 collections; 24-353 objects per
  collection were kept one cycle longer for the finalizers.
- The frame-locked bench (without `--bench-realtime`) prints the same 1,355
  `[bench]` lines as main. Its `[gc]` lines run at the same allocation counts;
  alive is 23-300 objects higher (the finalized objects kept one cycle).
- `gc_runtime` (8 tests, among them a finalizer that stores into an object
  already marked and drops another one) and `--probe-gc`, also with
  `SLRR_GC_THREADS=1`.

Evidence: assets/validation/gc-pauses-740.txt.

Tried and dropped: raising the GC threads to `THREAD_PRIORITY_HIGHEST` for
the pause. On four E-cores the median moved 6.3 -> 6.0 ms (within run-to-run
noise), and one all-core run had a 166 ms collection, a spinning
high-priority task starving the others.

Remaining:
- Four E-cores: 6.3 ms median, 10.4 ms worst. The root providers take ~3.4 ms
  there against ~1.3 ms on all cores: the pool's three workers share the four
  cores with the render, submission and physics threads, and a source whose
  task is preempted holds back the end of the listing. Shorter would need
  root registries that are cheaper to walk (GameRef nodes and part records
  are hash-map nodes, one cache miss each), not more parallelism.
- Finalizer calls (0.3-0.6 ms median) stay on the host: they run script and
  native code, which is single-threaded.
- The sweep went from ~0.5 to ~0.4 ms (all cores) and ~0.9 to ~0.6 ms (four
  E-cores). What is left is serial on purpose: the hotkey pass
  (`host_input_forget_dead`), the OSD and font forget hooks and the heap
  compaction, which keeps heap order (finalizers run in heap order).
- Allocation rate and trigger: 84% of what a collection frees is `Vector3`
  (47%) and `Ypr` (37%) objects that position natives return to scripts, one
  new object per call as the original API does (scripts keep and change
  them), and 15% strings, mostly traffic `car_add`/`car_rem` commands. That
  rate is the scripts'. The trigger stays `max(8192, alive / 2)`: a collection
  every ~7.5 s. With the pause under 3 ms, the seconds with a collection have
  the same worst frame as the others within noise (11.7 against 10.3 ms), so
  spacing collections out would not remove a visible hitch.

## References consulted

- `repos/slrr-reverse/engine/Runtime/System/System_natives.cpp` documents
  `System.gc` (0x0047C060, delegating to 0x00417F80) and the zero-returning
  `runFinalization` (0x0047C070). Its host GC implementation is a placeholder.
- `repos/slrr-reverse/engine/Runtime/IO/IO_part2.inc` documents the idempotent
  enable/disable flag (0x00408780 / 0x00408720).
- `repos/SLRR_rev/docs/formats/tufa.md` distinguishes the source declarations
  from the installed classes and does not establish a complete GC algorithm.

Notification/callback dispatch and cooperative thread scheduling are described
in [scripting/runtime.md](runtime.md). Collision activation and the other
missing game subsystems remain separate work. Native code retaining managed
locals across a cooperative yield must use `Jvm::RootScope` or another explicit
root provider.

## GC eligibility cache and mark epochs (#110)

`src/jvm/gc.cpp:needs_finalizer` caches class eligibility, skipping descriptors
and empty-owner searches. New class insertion, game-root/classpath changes and
append-only native registration invalidate cached results. Real finalizers still
run through ordinary VM dispatch and retain once-only/resurrection behavior.

The weak heap address index is updated at allocation/sweep, checked before any
native-address dereference, and never acts as a GC root. Per-object epochs
replace temporary managed/marked hash sets; each collection gets a new epoch. Finalizer discovery walks a stable owning-vector prefix instead of
allocating another pointer snapshot. See "Collection costs and finalizer lookup (#110)" above for memory/CPU tradeoffs.

`gc_runtime` covers native/script finalizers, late class/native availability,
resurrection and allocations, invalid native pointers, roots/pinning/cycles and
locals/arguments on a suspended cooperative stack. The 60,000 mixed-object
fixture takes about 11ms to collect versus 168-171ms before; allocation costs
26-29ms versus 23ms before. The baseline/current logs and limits are recorded in
assets/validation/gc-lookup-epochs.txt. This is not a gameplay FPS measurement.
