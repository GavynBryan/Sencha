#pragma once

#include "identity/RandomKey.h"

#include "brush/BrushEvaluation.h"
#include "brush/BrushId.h"
#include "brush/BrushMesh.h"
#include "BrushCuts.h"
#include "BrushPlacementFacts.h"
#include "VolumeEvaluations.h"
#include "brush/BrushMeshStore.h"
#include "brush/BrushRecord.h"
#include "document/BrushComponents.h"
#include "selection/SelectableRef.h"

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <math/MathSchemas.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/extract/Camera.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/registry/Registry.h>
#include <zone/WorldPartitionIds.h>

#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class EditorScene
{
public:
    explicit EditorScene(Registry& registry);

    EntityId CreateBrush(Vec3d position, Vec3d halfExtents = { 0.5, 0.5, 0.5 });
    // Creates a brush entity from an explicit mesh (e.g. restoring a deleted brush
    // or loading). The mesh is moved into the store and the entity gets its id.
    EntityId CreateBrushFromMesh(const Transform3f& transform, BrushMesh mesh,
                                 BrushModifierStack modifiers = {});
    EntityId CreateCamera(Vec3d position);
    // A plain entity: just a LocalTransform, ready for game components added via
    // the inspector. The non-brush authoring path (the cook passes such entities
    // through unchanged).
    EntityId CreateEntity(Vec3d position);
    // As above, placed whole and named on `name` (NextEntityName).
    EntityId CreateEntity(const Transform3f& transform, std::string_view name);
    void DestroyEntity(EntityId entity);
    // Adopts an externally-created entity into the tracked list (used to restore
    // a deleted entity, which the registry recreates under a fresh id). Adoption
    // is also where identity is established, so every route into the scene mints
    // or claims exactly once; adopting an already-tracked entity does nothing.
    void TrackEntity(EntityId entity);

    // The smallest unused name on `base`: "Brush", then "Brush 1", "Brush 2"
    // and so on. Scans the tracked list's authored names (projection-expanded
    // instance entities included -- their names share the namespace).
    // `alsoTaken` lets a batch claim names it has assigned but not yet
    // written to an entity.
    [[nodiscard]] std::string NextEntityName(
        std::string_view base,
        const std::unordered_set<std::string>* alsoTaken = nullptr) const;

    // Replaces the tracked order with `order`, a permutation of the current
    // list (anything else is refused untouched). Sibling rows in the
    // hierarchy follow this order, and local entity records save in it;
    // instance records keep their own order, so a reorder involving a
    // placement's row holds for the session only.
    bool SetEntityOrder(std::span<const EntityId> order);
    void SetTransform(EntityId entity, const Transform3f& transform);
    // Places the entity at a world-space transform, converting through its
    // parent so the stored local transform stays the authored value. Everything
    // that positions an entity from something the user sees -- a gizmo drag, a
    // re-origin, a snap -- works in world space and belongs here; SetTransform
    // is for the local value itself.
    void SetWorldTransform(EntityId entity, const Transform3f& world);

    // The entity's spatial parent, invalid when it has none.
    [[nodiscard]] EntityId GetParent(EntityId entity) const;
    // Whether `ancestor` appears anywhere on `entity`'s parent chain. False for
    // the entity itself; bounded, so it terminates even over damaged parentage.
    [[nodiscard]] bool IsAncestorOf(EntityId ancestor, EntityId entity) const;
    // Records `parent` as the entity's spatial parent; an invalid parent clears
    // it. The local transform is untouched -- this is the raw relationship, and
    // whether the entity should hold its world position across the change is the
    // caller's decision, made with SetWorldTransform. Refuses (returns false)
    // a dead child, a dead parent, self-parenting, and any parent that is a
    // descendant of the child, so the scene can never hold a cycle.
    bool SetParent(EntityId child, EntityId parent);
    // The entities parented directly to `parent`, in tracked order.
    [[nodiscard]] std::vector<EntityId> ChildrenOf(EntityId parent) const;
    // Appends `root` and every descendant, parents before children. The order
    // is what subtree operations need in both directions: forward for restore
    // and duplication, reverse for leaf-up destruction.
    void CollectSubtree(EntityId root, std::vector<EntityId>& out) const;
    // Destroys `root` and every descendant, leaf-up, so no child ever survives
    // its parent. DestroyEntity on a lone parent instead hands its children to
    // their grandparent; this is for consumers that mean the whole branch.
    void DestroySubtree(EntityId root);
    // Rebuilds the brush's mesh as an axis-aligned box of the given half-extents
    // (the box-editing path; general mesh edits go through BrushOps verbs).
    void SetBrushHalfExtents(EntityId entity, Vec3d halfExtents);
    // Replaces the brush's stored mesh wholesale (used by mesh-edit verbs); the
    // modifier stack stays.
    void SetBrushMesh(EntityId entity, BrushMesh mesh);
    // Replaces the brush's modifier stack wholesale (every stack edit); the
    // mesh stays.
    void SetBrushModifiers(EntityId entity, BrushModifierStack modifiers);
    // Replaces the whole record (mesh and stack together) in one revision.
    void SetBrushRecord(EntityId entity, const BrushRecord& record);
    // The interactive evaluation policy every viewport-facing lookup uses; the
    // cook asks for BrushEvaluationPolicy::Cook() explicitly.
    void SetInteractiveEvaluationPolicy(const BrushEvaluationPolicy& policy)
    {
        InteractivePolicy_ = policy;
    }
    [[nodiscard]] const BrushEvaluationPolicy& InteractiveEvaluationPolicy() const
    {
        return InteractivePolicy_;
    }

    // Overwrites an existing component wholesale. Used by editor commands;
    // does nothing if the entity lacks the component.
    template <typename T>
    void SetComponent(EntityId entity, const T& value)
    {
        static_assert(!std::is_same_v<T, PersistentIdComponent>,
                      "Persistent identity changes go through EnsurePersistentId; "
                      "a wholesale write would desynchronize the scene's id index.");
        if (T* existing = Registry_.Components.TryGet<T>(entity))
            *existing = value;
    }

    // Recomputes every entity's WorldTransform from its LocalTransform and
    // parentage. The document has no single "mutation finished" point -- panels,
    // tools, and commands all write transforms at different points in the frame
    // -- so this is called once at the render extraction boundary, which is
    // after everything that can move an entity this frame and before anything
    // that reads where it ended up.
    void RefreshDerivedTransforms();

    // Destroys every entity in the scene.
    void Clear();

    // Rebuilds the entity list from the registry. Required after operations
    // that create entities without going through EditorScene (e.g. scene load).
    void SyncFromRegistry();

    // Mints a persistent entity id unused by any tracked entity. Editor-side by
    // design (the engine mints no random ids); bit 63 stays clear, reserved for
    // the runtime allocator namespace. The returned id is reserved immediately,
    // so a discarded mint is retired for the life of the document.
    [[nodiscard]] PersistentEntityId MintPersistentId();
    // From now on the ids minted follow from `seed`, so a replay mints the same ones.
    void SeedPersistentIds(std::uint64_t seed) { IdRng_.Seed(seed); }
    // The id an entity is known by across rebuilds and reloads; invalid without one.
    [[nodiscard]] PersistentEntityId PersistentIdOf(EntityId entity) const;
    // The entity known by `id` now; invalid when none is.
    [[nodiscard]] EntityId EntityWithPersistentId(PersistentEntityId id) const;
    // Establishes the document identity invariant on one entity: it keeps the
    // id it carries unless that id is unset, in the runtime namespace, or
    // already held by another tracked entity (a duplicate or copy-paste of a
    // live source), in which case it is minted fresh. Returns true when a mint
    // happened. Expects an entity not yet contributing to the id index, which is
    // why adoption calls it before the entity counts as tracked.
    bool EnsurePersistentId(EntityId entity);
    // Checks the document invariant a load must arrive at already satisfying:
    // every tracked entity carries a unique authored id. Reading a file is not
    // authoring, so a violation is reported rather than repaired — repairing on
    // load would rewrite the file's identities behind the user and hand the cook
    // ids the source never recorded.
    [[nodiscard]] bool ValidateIdentities(std::string* error) const;

    [[nodiscard]] bool HasEntity(EntityId entity) const;
    [[nodiscard]] uint32_t GetEntityCount() const;
    [[nodiscard]] std::span<const EntityId> GetAllEntities() const;
    // The authored local transform: what the inspector edits and what the scene
    // serializes. Correct answer only for a caller that also writes back a local
    // value, or that works purely in the entity's own frame.
    [[nodiscard]] const Transform3f* TryGetLocalTransform(EntityId entity) const;
    // Where the entity actually is. Every spatial consumer -- rendering,
    // picking, bounds, gizmo placement, geometry rebasing -- wants this one.
    // Falls back to the local transform for an entity that has not yet reached
    // a RefreshDerivedTransforms, which is the right answer for the unparented
    // entity such a read can only be about.
    [[nodiscard]] const Transform3f* TryGetWorldTransform(EntityId entity) const;
    [[nodiscard]] const BrushComponent* TryGetBrush(EntityId entity) const;
    // A live or baked brush: something the pointer can hit by its shape.
    [[nodiscard]] bool HasBrushBody(EntityId entity) const { return BrushRecordIdOf(entity).IsValid(); }
    [[nodiscard]] const BrushMesh* TryGetBrushMesh(EntityId entity) const;
    [[nodiscard]] const BrushRecord* TryGetBrushRecord(EntityId entity) const;
    [[nodiscard]] const BrushModifierStack* TryGetBrushModifiers(EntityId entity) const;
    // The entity's brush evaluated through its modifier stack (live brush or
    // dormant baked source), cached in the store. Pieces alias the stored mesh
    // and stay valid until the record next changes. Null when the entity has
    // no brush record.
    [[nodiscard]] const BrushEvaluated* TryGetBrushPieces(EntityId entity) const;
    [[nodiscard]] const BrushEvaluated* TryGetBrushPieces(EntityId entity,
                                                          const BrushEvaluationPolicy& policy) const;
    // Whether the entity's pieces are its record's evaluation, the same for
    // every placement of the record, rather than its own (a cut, a room's walls).
    [[nodiscard]] bool SharesRecordEvaluation(EntityId entity) const;
    // The dormant source mesh of a baked brush (see BakedBrushComponent).
    // Deliberately separate from TryGetBrushMesh: the mesh-edit paths must not
    // treat a baked entity as editable brush geometry; picking and bounds use
    // this to keep the entity clickable through its source shape.
    [[nodiscard]] const BakedBrushComponent* TryGetBakedBrush(EntityId entity) const;
    [[nodiscard]] const BrushMesh* TryGetDormantBrushMesh(EntityId entity) const;
    // True when another entity shares this entity's brush mesh (live or dormant):
    // the entity is one placement of an instance group.
    [[nodiscard]] bool IsBrushInstanced(EntityId entity) const;
    [[nodiscard]] const CameraComponent* TryGetCamera(EntityId entity) const;
    // World AABB of a brush entity's authored mesh alone: nullopt when it has
    // no brush mesh/transform or the mesh is empty. For what edits the source
    // (re-origin anchors, the resize gizmo's frame).
    [[nodiscard]] std::optional<Aabb3d> SourceWorldBounds(EntityId entity) const;
    // World AABB of everything the brush evaluates to (every modifier piece):
    // for framing, selection boxes, zone bounds, thumbnails, and placement
    // against the visible result. Two names so each consumer chooses on
    // purpose; they agree for a brush without modifiers.
    [[nodiscard]] std::optional<Aabb3d> EvaluatedWorldBounds(EntityId entity) const;
    // What a selection spans: each selected entity's evaluated bounds, or its
    // position when it has none (a light, an empty); nullopt when nothing does.
    [[nodiscard]] std::optional<Aabb3d> SelectionWorldBounds(std::span<const SelectableRef> selection) const;
    // The retained world-space facts every interactive consumer reads: piece
    // placements and bounds, union and source bounds, source world elements.
    // Queries validate their key on access, so they are exact in the same
    // frame as the edit that changed them.
    [[nodiscard]] const BrushPlacementFacts& PlacementFacts() const { return PlacementFacts_; }
    [[nodiscard]] Registry& GetRegistry();
    [[nodiscard]] const Registry& GetRegistry() const;

    // Per-entity editor view flags (visibility / lock). These are editor-only
    // annotations — NOT ECS components — so they never enter the registry the
    // game module sees, nor serialize as gameplay data. Stored sparsely by slot
    // index (default: visible + unlocked) and cleared when the slot is destroyed
    // so a reused index can't inherit a stale flag. Hidden entities are skipped by
    // the renderers and picking; locked entities are skipped by picking.
    // The entity's own view flags: what its eye and lock toggles show and what
    // the document persists. Rendering and picking use the Effectively variants
    // instead -- a flag inherits down the hierarchy without overwriting any
    // child's own state, so unhiding a parent restores exactly what each child
    // had.
    [[nodiscard]] bool IsEntityVisible(EntityId entity) const;
    [[nodiscard]] bool IsEntityLocked(EntityId entity) const;
    void SetEntityVisible(EntityId entity, bool visible);
    void SetEntityLocked(EntityId entity, bool locked);
    // Own flag AND every ancestor's: what the viewport actually shows and what
    // picking may actually hit.
    [[nodiscard]] bool IsEntityEffectivelyVisible(EntityId entity) const;
    // Volume for a brush with BrushVolume, or an enabled Subtract on an outward
    // brush (an invisible cutter). An Inner brush with Subtract stays Solid: it
    // draws the passage it opens.
    [[nodiscard]] BrushRole RoleOf(EntityId entity) const;
    // A live brush whose stack holds an enabled Subtract: an outward one cuts
    // solids, an Inner one opens the rooms it touches.
    [[nodiscard]] bool IsCutter(EntityId entity) const;
    // What the cutters did to each brush they reach (BrushCuts.h).
    [[nodiscard]] const BrushCuts& Cuts() const { return Cuts_; }
    // Advances whenever an entity joins or leaves the tracked list.
    [[nodiscard]] std::uint64_t MembershipVersion() const { return MembershipVersion_; }
    // Advances whenever an entity is hidden or shown.
    [[nodiscard]] std::uint64_t VisibilityVersion() const { return VisibilityVersion_; }
    // Advances when a transform is set, and when a refresh finds a world
    // transform written since the last one; a refresh in which nothing moved
    // leaves it alone.
    [[nodiscard]] std::uint64_t TransformVersion() const { return TransformVersion_; }
    [[nodiscard]] bool IsEntityEffectivelyLocked(EntityId entity) const;

    // The brush mesh store (serialized as a sidecar by EditorDocument).
    [[nodiscard]] BrushMeshStore& GetBrushMeshStore() { return BrushMeshes; }
    [[nodiscard]] const BrushMeshStore& GetBrushMeshStore() const { return BrushMeshes; }

private:
    [[nodiscard]] BrushId BrushRecordIdOf(EntityId entity) const;

    Registry& Registry_;
    std::vector<EntityId> Entities;
    BrushMeshStore BrushMeshes;
    mutable VolumeEvaluations Volumes_;
    mutable BrushCuts Cuts_;
    std::uint64_t MembershipVersion_ = 0;
    std::uint64_t VisibilityVersion_ = 0;
    std::uint64_t TransformVersion_ = 0;
    std::uint32_t TransformsCheckedAt_ = 0; // the frame of the last check
    BrushEvaluationPolicy InteractivePolicy_ = BrushEvaluationPolicy::Interactive(4096);
    BrushPlacementFacts PlacementFacts_{ *this }; // after the store and policy it reads
    // Persistent-id minting entropy (per document, like WorldDocument's Rng_).
    RandomKeySource IdRng_;
    // Every persistent id spoken for in this document: held by a tracked entity
    // or reserved by a mint. Minting and duplicate detection are lookups against
    // it rather than scans of the entity list, which is what keeps a bulk paste
    // linear. Rebuilt by SyncFromRegistry; released by DestroyEntity so undo can
    // restore an id.
    std::unordered_set<uint64_t> TakenIds_;
    // Sparse editor view flags keyed by slot index (membership = non-default).
    // Editor view flags, keyed by the entity's persistent id rather than its
    // slot index: slots recycle across projection rebuilds and undo restores,
    // and an index key would silently hand one entity's hide/lock to whatever
    // occupies the slot next. The persistent id cannot alias. A key of zero
    // (an unidentified scratch entity, or a stale handle whose slot was
    // reused) is never stored and always reads visible + unlocked.
    [[nodiscard]] std::uint64_t FlagKeyOf(EntityId entity) const;
    std::unordered_set<std::uint64_t> HiddenEntities;
    std::unordered_set<std::uint64_t> LockedEntities;
};
