# Sencha ECS: Component Traits

`ComponentTraits<T>` is the opt-in specialization point for per-component lifecycle
behavior. The default specialization is empty — zero overhead for components without hooks.

---

## What ComponentTraits provides

```cpp
// engine/include/ecs/ComponentTraits.h

template <typename T>
struct ComponentTraits
{
    // Default: no hooks.
};

// Concept checks used by World and CommandBuffer to detect hooks:
template <typename T>
concept ComponentHasOnAdd =
    requires(T& component, World& world, EntityId entity)
    { ComponentTraits<T>::OnAdd(component, world, entity); };

template <typename T>
concept ComponentHasOnRemove =
    requires(const T& component, World& world, EntityId entity)
    { ComponentTraits<T>::OnRemove(component, world, entity); };
```

Hook presence is detected via C++20 concepts — you do not need to set boolean flags.
Define `OnAdd` if the component has add behavior; define `OnRemove` if it has remove
behavior. You can define one without the other.

Current implementation note: hooks dispatch only for non-empty component types.
Empty tag components have no stored object pointer, so they should not rely on
`OnAdd` or `OnRemove`.

---

## Adding hooks

Declare the specialization in the component's own header, and put the hook
bodies in the matching `.cpp` so that naming the component does not pull its
services or `World` into every include graph that mentions it:

```cpp
// engine/include/world/identity/PersistentIdComponent.h

template <>
struct ComponentTraits<PersistentIdComponent>
{
    static void OnAdd(PersistentIdComponent& component, World& world, EntityId);
    static void OnRemove(const PersistentIdComponent& component, World& world, EntityId);
};
```

### Asset fields

A component whose schema tags a field `.AsAsset()` owns one reference to that
asset for as long as it carries the value. The hooks for that are not written
per component: `SchemaAssetOwnership<T>` (`world/ComponentAssetOwnership.h`)
walks the flattened schema, retains every asset leaf through the World's
`AssetStoreTable` resource on add, and releases them in reverse on remove.
The traits inherit it, after the schema is visible:

```cpp
// engine/include/render/StaticMeshComponent.h

template <>
struct ComponentTraits<StaticMeshComponent>
    : SchemaAssetOwnership<StaticMeshComponent> {};
```

A component with more to do on removal declares its own `OnRemove` and calls
the inherited one last, so the asset outlives whatever still uses it
(`AudioSourceComponent` stops its voice first). The table is keyed by asset
kind and arity; the host that owns the caches installs it with
`AssetSystem::Stores()` and replaces it with an empty table before the caches
are destroyed. A World with no table, or a table with no store for a field's
kind, holds nothing for that field, which is what lets tests build worlds
with no graphics services.

Hook signatures:

```cpp
// OnAdd receives a mutable reference to the just-added component.
static void OnAdd(T& component, World& world, EntityId entity);

// OnRemove receives a const reference — the component is about to be removed.
static void OnRemove(const T& component, World& world, EntityId entity);
```

---

## When hooks fire

| Operation                               | Hook fired         | Timing                          |
|-----------------------------------------|--------------------|----------------------------------|
| `world.AddComponent<T>(entity, value)`  | `OnAdd` for non-empty T | Immediately, inline              |
| `world.RemoveComponent<T>(entity)`      | `OnRemove` for non-empty T | Before the entity moves archetype|
| `world.ReplaceComponent<T>(entity, value)` | `OnAdd` for the new value, then `OnRemove` for the old | Immediately, inline |
| a serializer loading over a component the entity has | the same, or neither when the value is the same | Immediately, inline |
| `world.DestroyEntity(entity)`           | `OnRemove` for every non-empty hooked component | Before the row is removed |
| `cmds.AddComponent<T>(entity, value)`   | `OnAdd` for non-empty T | During `CommandBuffer::Flush`    |
| `cmds.RemoveComponent<T>(entity)`       | `OnRemove` for non-empty T | During `CommandBuffer::Flush`    |
| `cmds.DestroyEntity(entity)`            | `OnRemove` for every non-empty hooked component | During `CommandBuffer::Flush` |
| `World` destruction / move-assignment   | `OnRemove` for every live non-empty hooked component | Before resources are destroyed |

Hooks run **synchronously** at the call site (for direct mutations) or during flush (for
command buffer operations). They execute in the order commands were recorded for
command-buffer flushes.

Destruction fires an entity's hooked components in column (registration) order,
deterministically, and observes the destroyed entity's own values — hooks run
before the swap-remove that backfills the row. World teardown drains every live
hooked component the same way **before** destroying resources, so a hook that
releases against a `World` resource (the retain/release pattern above) can always
reach its service. There is no path on which a hooked component leaves the world
without its `OnRemove` firing.

---

## What hooks may do

Hooks may:

- Read and write resources via `world.TryGetResource<T>()` / `world.GetResource<T>()`.
- Retain or release external assets (ref-count handles, GPU resource lifetimes).
- Emit log messages.
- Read and mutate already-present components on the same entity via
  `world.TryGet<OtherComponent>(entity)` — **but only components that the hook did not
  add or remove**, because the entity's archetype is in mid-transition.

Hooks must **not**:

- Call `world.AddComponent`, `world.RemoveComponent`, `world.CreateEntity`, or
  `world.DestroyEntity` — directly or via a command buffer. This is enforced by
  `World::LifecycleHookDepth` and will assertion-fail in debug builds.
- Perform cascading structural mutations. If cascading behavior is needed, the system
  that originated the command records the cascade *before* the flush, not inside the hook.

---

## Batching and hooks

`CommandBuffer::Flush` detects contiguous runs of `AddComponent<T>` or
`RemoveComponent<T>` commands for the same `T` **where T has no lifecycle hook** and
executes them as a batch (one bulk archetype move instead of N individual moves). If T
has a hook, the batch optimization does not apply — each command executes individually in
record order to preserve hook semantics.

If you add a hook to a component that is frequently added/removed in bulk, measure the
performance impact. See `docs/ecs/decisions.md` D1.5 for the batching strategy.

---

## Discovering all hooked components

```sh
rg "ComponentTraits<" engine/include engine/src
```

By design, `ComponentTraits` specializations live in the component's own header.
`rg ComponentTraits` in the engine tree lists every component with hooks.

---

## When to use hooks vs. when not to

**Use hooks for:**

- External resource retain/release tied to component lifetime (`StaticMeshComponent`
  mesh handle, `AudioComponent` clip handle).
- Logging that a component was added or removed for debugging.
- Registering an entity with an external service that must know the exact add/remove order.

**Do not use hooks for:**

- Structural mutations (adding another component, destroying the entity). Record those
  commands explicitly in the system before flush.
- Cross-entity side effects that depend on multiple entities' component state — that is
  a system, not a hook.
- High-frequency per-frame state. Hooks run at structural-change time, not per-frame.

The rule is intentionally small: hooks are synchronous, traceable, and minimal.
They are not an observer bus.

---

## Derived components

A component can declare the set it cannot work without:

```cpp
template <>
struct ComponentTraits<CharacterMovement>
{
    using DerivedComponents = std::tuple<MovementIntent, KinematicState, SupportState /* … */>;
};
```

Adding the component provisions everything in that set the entity does not
already carry, default-constructed. This is for per-tick scratch a system reads
and writes — the request, the resolved coefficients, the composed output — where
a missing column is not a missing setting but an entity that silently stops
matching the query that would have moved it. It is not for state that has to be
seeded from something: the provision is `T{}` and nothing else.

**Every route into a `World` applies it.** The `World` records each component's
declared set at registration, which is the last place it knows the type, so the
routes that address a component only by id apply it too: `CommandBuffer`'s flush
(both its single and its coalesced-batch add), and an editor adding a component
chosen from a registry. The batch importer reaches the same set by a different
route — the sealed `WorldComponentSchema` folds it into a transitive closure and
`BuildEntitySignature` ORs it in, so an imported entity costs one row migration
instead of one per owed component. `test/ecs/DerivedComponentTests.cpp` binds
the routes to the same result.

Consequences worth knowing:

- **Nothing is ordered.** An owed component's `OnAdd` may not assume a sibling
  has arrived yet.
- **Add-if-missing**, so a duplicate in a declared set is harmless and a cycle
  terminates on what is already there. The schema additionally refuses a
  component that owes itself, at `Seal`.
- **A component the `World` never registered is skipped**, so a fixture or a
  tool world with a partial vocabulary stays valid — and builds a smaller entity
  than the runtime would from the same data, which is why an authoring world
  should register the same vocabulary the game does.
- **Removal does not un-provision.** Removing the component that owed a set
  leaves the set behind, at runtime and in an editor alike.
- The editor's inspector shows what an entity carries beyond what its file
  describes, so a provisioned set is visible rather than a surprise.
