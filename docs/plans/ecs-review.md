# ECS Correctness, Readability, and Cleanup Review

Audit of `engine/include/ecs/` and `engine/src/ecs/` (25 files, 4,179 lines) plus adjacent world-layer ECS wrappers (`engine/include/world/registry/Registry.h`, `engine/include/world/ResourceRegistry.h`).

## Summary

| Category | Findings |
|---|---|
| Critical correctness bugs | 1 (`CommandBuffer::Flush` lifecycle-hook bypass on overwrite) |
| High correctness / safety bugs | 4 (`Query` traps & `const World` mutation, `ForEachComponent` missing guard & exception safety, `WorldComponentSchema` blind-TU hook bypass, `World::Resources` teardown order & UAF) |
| Medium correctness / perf bugs | 7 (`ChunkBlockPool` `noexcept` allocs, `ReplaceComponentRaw` alignment UB, `ComponentId` bounds & `ColumnSpan` null UB, unguarded public batch APIs, `DispatchPartitionMoves` off-by-one, stranded partial chunks & 98.4% tag-chunk waste, unmixed `EntityIdHash`) |
| Low / hygiene issues | 6 (O(N) `EntityRegistry::Count`, hardcoded `SigHash` word count, double-hash `TryRead`, O(N) schema lookup, unchecked null pool, assignment on uninitialized slab) |
| Excessive migration / pre-game compatibility cruft | 6 areas (split `ComponentMetas`/`Provisioning`, dual `World::Resources`/`ResourceRegistry`, dual identity paths, prefix-tolerant `Apply`, frozen-ABI prose, redundant wrapper overloads) |
| Readability sabotage | 19.7% comment density (67 blocks > 3 lines), stale/contradictory comments, 1,546-line header-only `World.h` with 6× copy-pasted row migration, dead fields & unused includes |

---

## 1. Correctness Bugs & Undefined Behavior

### C1. `CommandBuffer::Flush` overwrites existing components with raw `memcpy`, bypassing `OnAdd` and `OnRemove` hooks (Critical)

- **Where:** `engine/src/ecs/CommandBuffer.cpp` lines 54–58, 64, 90–94, 145–149, 184–186.
- **What is wrong:**
  1. In commit `ade0cfb4f`, Claude added an `overwrite` lambda that writes directly via `std::memcpy(W->GetComponentRaw(entity, id), payload, size)`.
  2. When `CommandBuffer::AddComponent<T>(entity, newValue)` flushes on an entity that already carries `T` (or when two `AddComponent<T>` commands target the same entity in one flush), `Flush` takes the `if (W->HasComponent(entity, id))` branch and calls `overwrite(...)` instead of `World::ReplaceComponentRaw`.
  3. On the batch path (line 64), `Flush` only checks `!hasAddHook(cmd.Payload.Id)`, not `!hasRemoveHook(cmd.Payload.Id)`. A component that defines only `OnRemove` (valid per `docs/ecs/component-traits.md`) still enters the batch loop and is overwritten via raw `memcpy`.
  4. `Commands.clear()`, `PayloadArena.clear()`, and `EndRecording()` run only at lines 184–186 after the loop. If any hook or allocation throws mid-flush, the buffer retains all recorded commands and a subsequent `Flush()` replays commands that already ran.
- **Why it is bad:** Every component whose `ComponentTraits` retain/release external resources (`StaticMeshComponent`, `AudioSourceComponent`, `AbilityGrants`, `EquipmentState`, `PersistentIdComponent`, etc.) leaks the replaced handle/list and leaves the new one unretained — eventually causing double-frees, dangling handles, or permanent leaks. Mid-flush exceptions corrupt world state on retry.
- **Proposed solution:**
  - Replace the raw `overwrite` lambda with `W->ReplaceComponentRaw(entity, id, payload)` (handling empty tags as a no-op).
  - Change the batch eligibility check at line 64 to `!hasAddHook(id) && !hasRemoveHook(id)` (or route already-present entities in the batch through `ReplaceComponentRaw`).
  - Move `Commands` and `PayloadArena` into locals (or guard `Clear()` with an RAII scope exit) at the start of `Flush()` so a throwing hook cannot leave already-executed commands queued.
  - Add regression tests in `test/ecs/LifecycleHookTests.cpp`: overwriting an existing hooked component (both `OnAdd+OnRemove` and `OnRemove`-only) via `CommandBuffer::AddComponent`, and two buffered `AddComponent` calls for a hooked component on the same entity.

---

### H1. `Query` allows `const World` mutation, silently accepts invalid/duplicate/tag accessors, and misses frame-0 writes (High)

- **Where:** `engine/include/ecs/Query.h` lines 20–32, 117, 164, 198, 256–289, 299–333; `engine/include/ecs/QueryAccessors.h` lines 12–13; `engine/include/ecs/World.h` line 1307; `engine/include/ecs/Archetype.h` line 146.
- **What is wrong:**
  1. **Mutating through `const World&`:** `Query` takes `const World& world` unconditionally (line 117), and line 198 does `Archetype& arch = *W->GetArchetypes()[archIdx]`. Because dereferencing `const std::unique_ptr<Archetype>` yields a non-const `Archetype&`, `Query<Write<T>>` compiles against a `const World&` and mutates component bytes and `LastWrittenFrames`.
  2. **Unknown accessors silently match everything:** `AddAccessorToSigs` (lines 256–277) has no `else static_assert(...)`. Writing `Query<Position>` instead of `Query<Read<Position>>` compiles cleanly with an empty `RequiredSig` and visits every archetype in the world.
  3. **Duplicate accessors corrupt `CachedIds` / write out of bounds:** Lines 262, 269, and 275 write `CachedIds[AccessorIndexOf<A, Accessors...>::value] = id`, which always finds the *first* occurrence of `A`. `Query<Write<A>, Write<A>>` leaves `CachedIds[1] == 0` (the first registered `ComponentId`). `PopulateOne<1>` then resolves component `0` and `BumpOneWrite<1>` either stamps the wrong column or writes `LastWrittenFrames[UINT32_MAX]` out of bounds in release builds.
  4. **Tag components in `Read<Tag>`, `Write<Tag>`, `Changed<Tag>`:** None of these reject empty structs (`std::is_empty_v<T>`). `Write<Tag>` sets `ColIndices[I] = UINT32_MAX` and `ScopedWritePublish` calls `BumpOneWrite` at the end of every visited chunk — asserting in debug and performing an out-of-bounds heap write in release even if the callback never calls `view.Write<Tag>()`. `Changed<Tag>` scans `chunk.Columns` (where tags have no column) and always returns `true`.
  5. **Frame-0 `Changed<T>` blind spot & doc contradiction:** `World::FrameCounter` starts at `0`, `Chunk::LastWrittenFrames` initializes to `0`, and `PassesChangedFilter` tests `ColumnLastWrittenFrame(c) <= referenceFrame`. Everything created or written on frame 0 has `LastWrittenFrame == 0` and is skipped by `Changed<T>` with the default `referenceFrame = 0`, contradicting both `QueryAccessors.h` ("at or after") and `docs/ecs/queries.md` ("defaults to 0, which matches any chunk that has ever been written").
- **Why it is bad:** Silent type mistakes turn into heap corruption in release builds (`Write<Tag>`, duplicate `Write<T>`), silent full-world scans (`Query<T>`), violated const-correctness, and frame-0 bugs where freshly spawned entities are invisible to `Changed<T>` unless callers remember to call `AdvanceFrame()` first.
- **Proposed solution:**
  - Add compile-time validation on `Query<Accessors...>`:
    - Every accessor must satisfy `IsRead || IsWrite || IsWith || IsWithout || IsChanged`.
    - `Read<T>`, `Write<T>`, and `Changed<T>` must satisfy `!std::is_empty_v<T>`.
    - Reject duplicate accessors and contradictory pairs (`Read<T>` + `Write<T>`, `With<T>` + `Without<T>`).
    - Index `CachedIds` by `std::index_sequence_for<Accessors...>` instead of `AccessorIndexOf`.
  - Constrain constructors so `Query` accepts `const World&` only when `(!IsWrite<Accessors>::value && ...)`; require mutable `World&` whenever any `Write<T>` is present.
  - Decide one clean frame-0 rule: either start `World::FrameCounter` at `1` (so `0` unambiguously means "never written" and `referenceFrame = 0` matches frame-1 writes) or update `QueryAccessors.h` and `docs/ecs/queries.md` to state the exact `>` semantics. Starting `FrameCounter` at `1` is cleaner and removes the frame-0 special case.

---

### H2. `World::ForEachComponent` has no `QueryScope` guard, an exception-unsafe version bump, and silent tag no-ops (High)

- **Where:** `engine/include/ecs/World.h` lines 695–751.
- **What is wrong:**
  1. Neither the non-const nor `const` overload creates a `World::QueryScope(*this)`.
  2. The non-const overload calls `chunk.BumpColumnVersion(col, FrameCounter)` at line 720 *after* the row loop, with no RAII guard (unlike `Query::ScopedWritePublish`).
  3. Calling `ForEachComponent<Tag>` on an empty tag type compiles and silently visits zero entities (`chunk.FindColumn(id)` returns `UINT32_MAX`).
- **Why it is bad:** Structural mutations inside a `ForEachComponent` callback will not assert in debug builds and can reallocate `ArchetypeList`/`arch.Chunks` or swap-and-pop rows mid-iteration (use-after-free or skipped rows). A throwing callback leaves mutated rows invisible to `Changed<T>`.
- **Proposed solution:**
  - Add `static_assert(!std::is_empty_v<T>, "ForEachComponent requires a non-tag component");` to both overloads.
  - Construct `const QueryScope queryScope(*this);` at entry to both overloads.
  - Use a small RAII guard in the non-const overload so `chunk.BumpColumnVersion(col, FrameCounter)` runs even if `fn` throws.
  - Add death/exception tests in `test/ecs/QueryScopeTests.cpp`.

---

### H3. `WorldComponentSchema::SetComponentBytes` breaks the blind-TU lifecycle-hook invariant (High)

- **Where:** `engine/include/ecs/WorldComponentSchema.h` lines 162–178.
- **What is wrong:** `entry.Write` branches at compile time on `if constexpr (ComponentHasOnAdd<T> || ComponentHasOnRemove<T>)`. If `schema.Add<T>()` is instantiated in a translation unit that does not have `ComponentTraits<T>` in scope, it compiles the `else` branch — raw `std::memcpy` onto `world.TryGet<T>(entity)` — bypassing hooks that `World` registered.
- **Why it is bad:** It directly violates the runtime-registered lifecycle contract pinned by `test/ecs/RegisteredLifecycleTests.cpp`. Snapshot/replication writes to a hooked component from a blind TU will leak handles or corrupt ref counts.
- **Proposed solution:** Route `entry.Write` unconditionally through `world.ReplaceComponent<T>(entity, value)` (or `world.ReplaceComponentRaw`), which already inspects `ComponentMetas[id].OnAddHook` / `OnRemoveHook` at runtime — zero hook cost when null, always right when non-null.

---

### H4. `World::Resources` teardown has non-deterministic order and a use-after-free hazard (High)

- **Where:** `engine/include/ecs/World.h` lines 896–950, 1301–1303, 1317–1326.
- **What is wrong:**
  1. `ClearOwnedTypeErased` iterates `std::unordered_map` — destruction order depends on `std::type_index` hash/bucket layout rather than reverse registration order.
  2. `value.first` is neither nulled nor erased before calling `value.second(value.first)`. If resource B's destructor accesses `world.TryGetResource<A>()` after A was already deleted, it receives a dangling pointer.
  3. Resources are keyed by `std::type_index(typeid(T))`, which is fragile across shared-library game-module boundaries and hashes a type name on every lookup (already noted in `docs/deferred.md`).
- **Why it is bad:** Non-deterministic teardown order causes flaky shutdown crashes that only reproduce on certain platforms or bucket layouts, and back-pointer lookups during teardown silently UAF.
- **Proposed solution:**
  - Store resources in a single unified `ResourceStore` (replacing both `World::Resources` and `ResourceRegistry`; see Section 2) with a dense `std::vector` recording insertion order, and destroy in **reverse insertion order**, nulling each slot's pointer before invoking its deleter.
  - Replace `std::type_index` with a fast module-safe key (or dense per-type index where module boundaries don't cross, and stable hash where they do).

---

### M1. `ChunkBlockPool::Release` is `noexcept` yet heap-allocates, and `Acquire` leaks `Counts.InUse` on throw (Medium)

- **Where:** `engine/src/ecs/ChunkBlockPool.cpp` lines 32–82.
- **What is wrong:**
  1. `Release` is marked `noexcept` but calls `Retained.push_back(block)` and `surplus.assign(...)` inside the mutex lock. Either allocation throwing `std::bad_alloc` immediately invokes `std::terminate()`.
  2. Even on the happy path, every trim heap-allocates a `std::vector<std::uint8_t*> surplus` under the lock, even though `Counts.InUse` decreases by only 1 per `Release`, so `limit` drops by at most 1 and at most 2 blocks can ever be surplus.
  3. `Acquire` increments `Counts.InUse` and `Counts.FromAllocator` *before* calling `NewBlock()`. If `NewBlock()` throws `std::bad_alloc`, `Counts.InUse` stays permanently leaked and `~ChunkBlockPool()` asserts.
- **Why it is bad:** Violating `noexcept` terminates the process instead of propagating allocation failure, adds unnecessary heap traffic under a mutex, and corrupts pool accounting on failure.
- **Proposed solution:**
  - In `Release`: compute `limit` first; if `Retained.size() >= limit`, don't push `block` onto `Retained` — delete `block` directly and pop at most 1 extra surplus block into a stack variable (`std::uint8_t* extra = nullptr`). Only `Retained.push_back` when `Retained.size() < limit` (or pre-reserve / fall back to deleting `block` on `bad_alloc`). Zero heap allocations on trim.
  - In `Acquire`: allocate via `NewBlock()` *before* incrementing `Counts.InUse` / `Counts.FromAllocator` (or roll back the counters on catch).

---

### M2. Over-alignment UB in `World::ReplaceComponentRaw` and unguarded `alignof(T) > 64` in `Archetype` (Medium)

- **Where:** `engine/include/ecs/World.h` lines 134, 387–409; `engine/include/ecs/Archetype.h` line 60.
- **What is wrong:**
  1. `ReplaceComponentRaw` copies the old bytes into `std::vector<std::byte> previous(meta.Size)` and passes `previous.data()` to `meta.OnRemoveHook`, which casts to `const T*` and dereferences it. For any component with `alignof(T) > alignof(std::max_align_t)` (e.g. `alignas(32)` or `alignas(64)`), `previous.data()` can be misaligned (UB / SIMD fault). It also heap-allocates on every call.
  2. Neither `World::RegisterComponent<T>` nor `Archetype::BuildLayout` asserts `alignof(T) <= kChunkBlockAlignment` (64). Any component with alignment > 64 gets misaligned columns inside the 64-byte-aligned chunk block.
- **Why it is bad:** Silent alignment UB and unnecessary per-call heap allocations.
- **Proposed solution:**
  - Add `static_assert(alignof(T) <= kChunkBlockAlignment, "Component alignment exceeds chunk block alignment (64).");` in `World::RegisterComponent<T>` and `WorldComponentSchema::Add<T>`.
  - In `ReplaceComponentRaw`, use an `alignas(kChunkBlockAlignment) std::byte stackBuffer[512]` fast path and `::operator new(meta.Size, std::align_val_t{ meta.Alignment })` (with matching aligned delete RAII guard) only when `meta.Size > sizeof(stackBuffer)`.

---

### M3. Missing bounds checks on `ComponentId`, unregistered signature bits, and `Chunk::ColumnSpan` null UB (Medium)

- **Where:** `engine/include/ecs/World.h` lines 274–305, 609–636, 653–689; `engine/include/ecs/Chunk.h` lines 95–108.
- **What is wrong:**
  1. `HasComponent(entity, id)` and both `GetComponentRaw(entity, id)` overloads pass `id` straight to `std::bitset<256>::test(id)`. Passing `InvalidComponentId` (returned by `GetComponentIdByType` for unregistered components) throws `std::out_of_range`, unlike `GetMeta(id)` and `DeclaredOwedComponents(id)` which bounds-check `id`.
  2. `CreateEntityWithSignature` and `AssignEmptyEntitySignature` never assert that every set bit in `sig` is `< ComponentMetas.size()`. An unregistered bit makes `HasComponent` return `true` while no metadata or column exists.
  3. `World::TryGet<T>` calls `GetComponentId<T>()` (asserts in debug, dereferences `TypeToId.end()` in release on unregistered `T`), inconsistent with `HasComponent<T>`, `CountComponents<T>`, and `ChunkView::TryRead<T>` which all return `false`/`0`/`{}`.
  4. `Chunk::ColumnSpan<T>` computes `Data + Columns[col].Offset` without checking `Data != nullptr` or `RowCount == 0`. On a reclaimed empty chunk (`Data == nullptr`), `nullptr + non_zero_offset` is pointer-arithmetic UB.
- **Why it is bad:** `InvalidComponentId` crashes with an unhandled exception, inconsistent unregistered-type behavior surprises callers, and `ColumnSpan` trips UBSan on empty chunks.
- **Proposed solution:**
  - Bounds-check `if (id >= ComponentMetas.size()) return false / nullptr;` in `HasComponent(EntityId, ComponentId)` and `GetComponentRaw`, and `assert(id < ComponentMetas.size())` in mutating `*Raw` methods.
  - Assert in `GetOrCreateArchetype` (debug) that no bit `>= ComponentMetas.size()` is set in `sig`.
  - Make `TryGet<T>` check `const ComponentId id = GetComponentIdByType(ResolveComponentTypeId<T>()); if (id == InvalidComponentId) return nullptr;` (one hash lookup, consistent with `HasComponent<T>` and safe on unregistered types).
  - In `Chunk::ColumnSpan`, return `{}` when `RowCount == 0` and `assert(Data != nullptr)` otherwise.

---

### M4. Public `World::AddComponentsRawBatch` / `RemoveComponentsRawBatch` remain unguarded against duplicates and hooks (Medium)

- **Where:** `engine/include/ecs/World.h` lines 1131–1243; `engine/src/ecs/CommandBuffer.cpp` lines 8–17.
- **What is wrong:**
  1. `AddComponentsRawBatch` and `RemoveComponentsRawBatch` are `public:` on `World`. Commit `ade0cfb4f` patched duplicate-entity corruption inside `CommandBuffer` via `RunClaims`, leaving `World`'s public batch methods broken: calling them with a duplicate `EntityId` still writes two destination rows and calls `RemoveRow` twice (destroying an unrelated neighbor's row).
  2. Neither method asserts `ComponentMetas[id].OnAddHook == nullptr` / `OnRemoveHook == nullptr`.
  3. In `CommandBuffer::ClaimForRun`, `++CurrentRun` has no wraparound guard (wrapping to `0` collides with default-initialized `RunClaim{0, 0}`), and `RunClaims` grows monotonically to `maxEntityIndex + 1` forever without shrinking on `Clear()`.
- **Why it is bad:** A public `World` method that silently corrupts unrelated entities if called directly violates single-owner invariants.
- **Proposed solution:**
  - Make `AddComponentsRawBatch` and `RemoveComponentsRawBatch` `private` on `World` with `friend class CommandBuffer;` (they have zero other callers), and add `assert(ComponentMetas[id].OnAddHook == nullptr)` / `assert(ComponentMetas[id].OnRemoveHook == nullptr)` inside them.
  - Guard `CurrentRun` wraparound: `if (++CurrentRun == 0) { RunClaims.clear(); CurrentRun = 1; }`.

---

### M5. `DispatchPartitionMoves` off-by-one assert + `PartitionFollowers::Follow` iterator invalidation (Medium)

- **Where:** `engine/src/ecs/PartitionFollowers.cpp` lines 19–42.
- **What is wrong:**
  1. After round `kMaxRounds - 1` (63), the loop exits and hits `assert(false && "partition followers kept moving entities after 64 rounds")` even if round 63's `followers->Follow(world, moves)` produced zero new moves and `world.PendingPartitionMoves().empty()` is `true`. In release builds, exceeding 64 rounds silently leaves unconsumed moves queued in `World`.
  2. `PartitionFollowers::Follow` iterates `Entries` by reference while invoking callbacks; a follower that registers or unregisters a follower invalidates the iterator.
- **Why it is bad:** False assertion failure on a valid 64-step chain, silent queue leak in release if a cycle occurs, and latent UB on re-entrant registration.
- **Proposed solution:**
  - Check `if (world.PendingPartitionMoves().empty()) return consumed;` before asserting; if moves remain in release, log an error once and drain them so they don't grow unboundedly across frames.
  - Snapshot `Entries` (or copy the small vector) before iterating in `Follow`.

---

### M6. `Archetype` permanently strands partially-filled chunks, and all-tag chunks waste 98.4% of 16 KB (Medium)

- **Where:** `engine/include/ecs/Archetype.h` lines 68–72, 156–168, 200–235.
- **What is wrong:**
  1. `GetOrAllocChunkWithSpace` only inspects `LastChunkByPartition_[partition]` (one chunk per partition). Earlier chunks that lose rows via `RemoveRow` are neither reclaimed (until completely empty) nor revisited for allocation.
  2. All-tag archetypes hardcode `RowsPerChunk = 64` (`64 * 4 = 256` bytes used out of a 16,384-byte pooled block — 98.4% wasted) instead of `ChunkSizeBytes / sizeof(EntityIndex) = 4096`.
- **Why it is bad:** Under steady-state spawn/despawn churn where even a single long-lived entity remains in each chunk, chunk memory grows without bound at 16 KB per 1-row chunk, and iteration wastes time scanning nearly-empty chunks.
- **Proposed solution:**
  - Track non-full chunks per partition (or scan/maintain a compact per-partition free-space list updated in `RemoveRow` when a chunk transitions from full to non-full, and cleared in `ReleaseChunk`).
  - Change all-tag `RowsPerChunk` from `64` to `static_cast<uint32_t>(ChunkSizeBytes / sizeof(EntityIndex))` (4,096).

---

### M7. `EntityIdHash` has zero mixing and puts constant `Generation` in the low 32 bits (Medium)

- **Where:** `engine/include/ecs/EntityId.h` lines 28–35.
- **What is wrong:** `(static_cast<std::size_t>(entity.Index) << 32) ^ static_cast<std::size_t>(entity.Generation)` does no mixing and places `Generation` (which is `1` for every never-recycled entity) in the low 32 bits. Used in 25+ `unordered_map`/`unordered_set` containers across net, render, abilities, effects, particles, and editor.
- **Why it is bad:** On power-of-two hash tables (MSVC `std::unordered_map` or any power-of-2 open-addressed map), every non-recycled entity hashes to bucket `1` — O(N²) lookup degradation. On 32-bit `size_t`, `<< 32` is UB.
- **Proposed solution:** Mix the combined 64-bit value with SplitMix64 (or Fibonacci multiply-xorshift):
  ```cpp
  std::uint64_t x = (static_cast<std::uint64_t>(entity.Index) << 32) | entity.Generation;
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return static_cast<std::size_t>(x);
  ```

---

### L1–L6. Low-Severity Correctness & Performance Papercuts

- **L1 — O(N) `EntityRegistry::Count()`** (`engine/include/ecs/EntityRegistry.h:100–118`): Scans all historical `Records` linearly instead of returning `Records.size() - FreeList.size()` in O(1); `GetAliveEntities()` calls `Count()` first and therefore scans `Records` twice.
- **L2 — `World::SigHash` hardcodes 4 words** (`engine/include/ecs/World.h:1266–1288`): No `static_assert(MaxComponents == 256)` and uses a function-local `static const ArchetypeSignature kWord(~0ULL)` (magic-static guard on every call). Make `kWord` `constexpr` or iterate `constexpr size_t kWords = (MaxComponents + 63) / 64`.
- **L3 — `ChunkView::TryRead<T>` double-hashes per chunk** (`engine/include/ecs/Query.h:74–80`): Calls `IsRegistered<T>()` + `GetComponentId<T>()` (two `unordered_map` lookups) plus linear `FindColumn` per chunk, and silently returns `{}` for tag types. Add `static_assert(!std::is_empty_v<T>)` and do one `GetComponentIdByType` lookup.
- **L4 — `WorldComponentSchema::Find` is O(N) linear scan** (`engine/include/ecs/WorldComponentSchema.h:312–318`): Scanned on every `SetComponentBytes` / `ImportComponent` / `InitializeComponent` call (and inside `std::sort` in `ComputeOwedClosures`). Add a `std::unordered_map<ComponentTypeId, std::size_t>` built at `Add`/`Seal` for O(1) lookup.
- **L5 — `World(std::shared_ptr<ChunkBlockPool>)` accepts `nullptr`** (`engine/include/ecs/World.h:93–96`): Crashes on first chunk allocation or `ChunkBlockStats()`. Assert non-null or fall back to `std::make_shared<ChunkBlockPool>()`.
- **L6 — `World::InitializeComponent` assigns over uninitialized bytes** (`engine/include/ecs/World.h:340`): Uses `*slot = value` on raw slab bytes instead of `std::memcpy(slot, &value, sizeof(T))` like `Archetype::WriteComponent` and `AddComponentRaw`.

---

## 2. Excessive Migration & Compatibility Cruft (Pre-Game Over-Preservation)

Sencha has **no shipped games and no games in development yet**, yet Claude has repeatedly treated internal ECS types, names, and layouts as frozen production ABIs and left migration shims behind instead of making clean direct changes:

1. **Dual Resource Bags (`World::Resources` vs `ResourceRegistry`)**
   - **Where:** `engine/include/ecs/World.h:896–950`, `engine/include/world/ResourceRegistry.h:16–86`, `engine/include/world/registry/Registry.h:31–35`.
   - **Why it is bad:** Two completely separate `std::unordered_map<std::type_index, ...>` resource containers exist for the same mechanism. `struct Registry` embeds *both* (`World Components` which owns `World::Resources`, plus `ResourceRegistry Resources` right beneath it) with a comment saying *"The field name is kept during the migration because much engine code already talks about a registry's 'components'"*.
   - **Proposed solution:** Consolidate onto one `ResourceStore` type (with deterministic reverse-insertion teardown and no UAF) and eliminate the duplicate bag. Rename `Registry::Components` or delete `Registry` once editor callers use `World` directly.

2. **Split `ComponentMetas` and `Provisioning` Parallel Vectors for Imaginary ABI Stability**
   - **Where:** `engine/include/ecs/World.h:1293–1297`.
   - **Why it is bad:** Comment explicitly justifies a second parallel vector (`Provisioning`) because *"ComponentMeta travels through installed headers"*. Keeping two index-aligned vectors in lockstep adds indirection and drift risk for zero benefit when there are no external shipped game binaries.
   - **Proposed solution:** Put `DeclaredOwed` and `AddDefault` directly in `ComponentMeta` (or a single internal `ComponentRecord`) and delete the parallel `Provisioning` vector.

3. **Dual Component Identity Mechanisms & "Content Migration" Phobia**
   - **Where:** `engine/include/ecs/ComponentTypeId.h:43–146`, `engine/include/ecs/ComponentAnnotations.h:28–30`.
   - **Why it is bad:** Maintains two overlapping identity resolution paths (`ComponentTypeKey<T>` via `ComponentDefinition<T>` or `SENCHA_DECLARE_COMPONENT_TYPE`, plus fallback `TypeSchema<T>::Name`) with priority rules and a 15-line warning forbidding typo fixes because *"cooked content and replication peers already name the component... Fixing the spelling would be a content migration, not a rename."*
   - **Proposed solution:** Pick one identity mechanism (`ComponentDefinition<T>` for generated components, `SENCHA_DECLARE_COMPONENT_TYPE` for test/unannotated structs), delete the `TypeSchema<T>::Name` fallback once all components are generated (commit `886aa8c35` already states *"Annotate the last engine components, so every one is generated"*), and drop the premature frozen-content warnings.

4. **Migration-Era Prefix Tolerance in `WorldComponentSchema::Apply`**
   - **Where:** `engine/include/ecs/WorldComponentSchema.h:214–227`, `docs/ecs/world-component-schema.md:50–52`.
   - **Why it is bad:** `Apply` tolerates a `World` that already manually registered a matching prefix *"during migration"*, obscuring who owns component registration and complicating invariants.
   - **Proposed solution:** Require `Apply` to run on an empty `World` (`world.RegisteredComponentCount() == 0`) once tests/editor construct worlds through schemas, or remove the migration rationale and document the exact contract in one line.

5. **Duplicate Type-Erased Dispatch in `WorldComponentSchema` vs `World`**
   - **Where:** `engine/include/ecs/WorldComponentSchema.h:49–73` vs `engine/include/ecs/World.h:39–55, 1056–1130`.
   - **Why it is bad:** `WorldComponentSchema::Entry` carries 6 per-type function pointers (`Register`, `Import`, `Initialize`, `Write`, `Defaults`, `Remove`) duplicating `World`'s own type-erased registration table — which is directly how bug **H3** (`if constexpr` hook bypass) drifted away from `World`.
   - **Proposed solution:** Let `World` own the single type-erased component operations (`AddRaw`, `InitializeRaw`, `ReplaceRaw`, `RemoveRaw`, `WriteDefaultBytes`), and shrink `WorldComponentSchema` to a thin registration recipe + transitive `Owed` closure.

6. **Redundant Migration-Framing Overloads & Historical Logs**
   - **Where:** `engine/include/ecs/StoragePartitionId.h:10–11`, `engine/include/ecs/Query.h:123–124`, `engine/include/ecs/World.h:249–273`, `engine/include/ecs/CommandBuffer.h:158–162`, `docs/ecs/MigrationPlan.md`, `docs/ecs/decisions.md` (1,100 lines).
   - **Why it is bad:** Default arguments (`StoragePartitionId partition = StoragePartitionId::Default()`) replace redundant 2-line forwarding overloads cleanly without framing normal APIs as "compatibility shims during migration". Meanwhile source comments still point readers to 1,100 lines of sparse-set migration history (`decisions.md D0.1–D4.5`).
   - **Proposed solution:** Collapse 2-line forwarding overloads into default parameters, remove "during migration" / "compatibility path" framing from headers, and stop referencing historical `MigrationPlan.md` / `decisions.md` entries from source files.

---

## 3. Readability Sabotage & Structural Bloat

### A. Essay-Length AI Comments Violating `CLAUDE.md`

`CLAUDE.md` requires: no comment block longer than 3 lines, no section banners, no references to plans/decisions/other engines, and comment density under ~10%.

Measured across the 25 ECS files:
- **716 comment lines vs 2,924 code lines = 19.7% comment density** (nearly 2× the limit).
- **67 comment blocks exceed 3 lines**, topped by 14- to 32-line essays:
  - `engine/include/ecs/ComponentTraits.h` — **54.3% comments** (32-line essay at lines 49–80, 16-line header, 9-line comment on a 10-line function).
  - `engine/include/ecs/ComponentTypeId.h` — **50.0% comments** (three 14–16 line ASCII-bordered banners citing `docs/plans/sencha-level-editor/01-...md, Pillar 1`).
  - `engine/include/ecs/ComponentAnnotations.h` — **53.5% comments** (38 comment lines for 33 lines of macros).
  - `engine/include/ecs/EntityText.h` — **56.2% comments** (9 lines of prose for 2 prototypes).
  - `engine/include/ecs/Chunk.h` — cites another engine ("Unity DOTS") and `decisions.md D0.1` / `D0.3`.
  - `engine/include/ecs/World.h` — **223 comment lines** of multi-paragraph rationale, ASCII section banners (`// ─── ...`), and `decisions.md` citations. Commit `71c5c9795` even had to repair a prior edit where Claude inserted `DieOfOversizedRow` *in the middle of `ProvideDerivedComponents`'s 10-line comment*.
- **Stale / actively contradictory comments:**
  - `engine/include/ecs/CommandBuffer.h:84–87` still says *"Grouping by source archetype for bulk moves is deferred to a later phase; record-order execution is already correct and produces one entity move per command"* — contradicting the batching implementation in `CommandBuffer.cpp`.
  - `test/ecs/WorldComponentSchemaTests.cpp:152–154` says *"no lifecycle hook"* directly above `RunsLifecycleHooksAsAReplace`.

### B. Monolithic 1,546-Line Header-Only `World.h` with 6× Copy-Pasted Migration Logic

- `engine/include/ecs/World.h` is **1,546 lines** with no `World.cpp`. Every non-template method (`CreateEntity`, `DestroyEntity`, `MoveEntityToPartition`, `DestroyPartition`, `ReplaceComponentRaw`, `AddComponentRaw`, `RemoveComponentRaw`, `AddComponentsRawBatch`, `RemoveComponentsRawBatch`, `GetOrCreateArchetype`, `DrainRemoveHooks`, `DieOfOversizedRow`, `ProvideDerivedComponents`, `MoveFrom`, `ClearOwnedTypeErased`, `ComponentIdsOn`, `LocateEntity`, `ChunkCount`, `EmptyChunkCount`) is inlined into the header, bloating compile times across the entire engine and burying the public API.
- The exact same row-migration sequence (`GetOrCreateArchetype` → `AddRow` → `MigrateRow` → `RemoveRow` → `SetLocationByIndex` → `SetLocation`) is copy-pasted across **6–8 methods** (`AddComponent`, `RemoveComponent`, `AddComponentRaw`, `RemoveComponentRaw`, `AddComponentsRawBatch`, `RemoveComponentsRawBatch`, `MoveEntityToPartition`, `AssignEmptyEntitySignature`). Fixing an invariant in one copy routinely leaves the others broken.

### C. Band-Aid Patching & Dead Clutter

- **Band-aid pattern (`ade0cfb4f`):** Left `World`'s broken public batch APIs unguarded and bolted `RunClaims` + a raw `memcpy` `overwrite` lambda onto `CommandBuffer`, breaking lifecycle hooks in the process.
- **Unused includes:** `#include <any>` in `engine/include/ecs/World.h:14`; `#include <array>` and `#include <cstring>` in `engine/include/ecs/Chunk.h:7–11`.
- **Dead fields & ignored parameters:**
  - `EntityLocation Source;` inside `struct Move` in both `World::AddComponentsRawBatch` (`World.h:1143`) and `World::RemoveComponentsRawBatch` (`World.h:1207`) — written and never read.
  - `ComponentPayload::Align` (`CommandBuffer.h:30`) and `size_t /*align*/` on `World::AddComponentRaw` / `AddComponentsRawBatch` — recorded, threaded through, and ignored.

---

## 4. Recommended Remediation Plan

### Phase 1 — Correctness & Safety Fixes (No Structural Churn)
1. Fix `CommandBuffer::Flush` overwrite to call `World::ReplaceComponentRaw`, guard batch adds on `!hasRemoveHook`, clear buffer state via RAII on throw, and guard `CurrentRun` wraparound (**C1**, **M4**).
2. Fix `WorldComponentSchema::Entry::Write` to dispatch through `World`'s runtime hooks instead of `if constexpr` (**H3**).
3. Add `QueryScope`, RAII column-version bump, and `!std::is_empty_v<T>` to `World::ForEachComponent` (**H2**).
4. Harden `Query` with compile-time accessor validation, duplicate/tag rejection, `const World&` restriction for `Write<T>`, and pack-indexed `CachedIds` (**H1**). Resolve the frame-0 `Changed<T>` rule (`FrameCounter = 1` or aligned docs).
5. Fix `ChunkBlockPool::Release` (no heap allocation inside `noexcept`) and `Acquire` (don't leak `Counts.InUse` on throw) (**M1**).
6. Fix `World::ReplaceComponentRaw` alignment (stack fast path + aligned heap fallback) and `static_assert(alignof(T) <= kChunkBlockAlignment)` (**M2**).
7. Bounds-check `ComponentId` in `HasComponent`/`GetComponentRaw`, validate signature bits, make `TryGet<T>` safe on unregistered types, and guard `Chunk::ColumnSpan` against `RowCount == 0` / null `Data` (**M3**).
8. Fix `DispatchPartitionMoves` off-by-one assert & `PartitionFollowers::Follow` iteration safety (**M5**).
9. Fix `EntityIdHash` mixing (**M7**), O(1) `EntityRegistry::Count()` (**L1**), `SigHash` `static_assert` (**L2**), `TryRead` single lookup (**L3**), `WorldComponentSchema` O(1) lookup (**L4**), null pool guard (**L5**), and `InitializeComponent` `memcpy` (**L6**).

### Phase 2 — Structural & Readability Cleanup
1. Move non-template `World` methods into a new `engine/src/ecs/World.cpp` and extract one private `TransitionEntity(EntityId, const ArchetypeSignature&)` helper to eliminate the 6× copy-pasted row-migration code.
2. Make `AddComponentsRawBatch` / `RemoveComponentsRawBatch` `private` (`friend class CommandBuffer;`), remove dead `Move::Source`, `ComponentPayload::Align`, ignored `/*align*/`, and unused includes (`<any>`, `<array>`, `<cstring>`).
3. Track non-full chunks per partition in `Archetype` so partially-empty chunks are reused, and set all-tag `RowsPerChunk = ChunkSizeBytes / sizeof(EntityIndex)` (**M6**).
4. Prune all 67 over-length comment blocks across `engine/include/ecs/` and `engine/src/ecs/` down to `CLAUDE.md`'s standard (≤ 3 lines, ≤ 10% density, no banners, no stale/contradictory prose, no plan/other-engine citations).

### Phase 3 — Delete Migration & Compatibility Cruft
1. Unify `World::Resources` and `ResourceRegistry` into one deterministic reverse-teardown resource store (**H4**), removing the duplicate bag from `Registry`.
2. Merge `Provisioning` into `ComponentMeta` (one vector, one owner).
3. Collapse `WorldComponentSchema`'s duplicate type-erased function pointers onto `World`'s single type-erased mutation API.
4. Remove the legacy `TypeSchema<T>::Name` fallback in `ComponentTypeId.h` (if all components use generated definitions or `SENCHA_DECLARE_COMPONENT_TYPE`), collapse 2-line forwarding overloads into default parameters, and delete "during migration" / "frozen content" prose.

### Verification
After each phase:
```sh
cmake --preset dev
cmake --build --preset dev --parallel
ctest --test-dir build -R 'ecs|Ecs|Lifecycle|Derived|Partition|Chunk|Query|WorldComponentSchema|WideSignature' --output-on-failure
ctest --preset dev
git diff --check
```
