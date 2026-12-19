#include "EditorScene.h"

#include "EntityNameComponent.h"

#include "brush/BrushBounds.h"
#include "brush/BrushOps.h"

#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformPropagation.h>

#include <ecs/Query.h>

#include <algorithm>
#include <utility>

EditorScene::EditorScene(Registry& registry)
    : Registry_(registry)
{
}

EntityId EditorScene::CreateBrush(Vec3d position, Vec3d halfExtents)
{
    Transform3f transform = Transform3f::Identity();
    transform.Position = position;
    return CreateBrushFromMesh(transform, BrushOps::MakeBox(halfExtents));
}

EntityId EditorScene::CreateBrushFromMesh(const Transform3f& transform, BrushMesh mesh,
                                          BrushModifierStack modifiers)
{
    World& world = Registry_.Components;
    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, LocalTransform{ transform });
    world.AddComponent(entity,
                       BrushComponent{ BrushMeshes.Create(std::move(mesh), std::move(modifiers)) });
    world.AddComponent(entity, PersistentIdComponent{ MintPersistentId() });
    world.AddComponent(entity,
                       EntityNameComponent{ InlineString<64>(NextEntityName("Brush")) });

    Entities.push_back(entity);
    ++MembershipVersion_;
    return entity;
}

EntityId EditorScene::CreateCamera(Vec3d position)
{
    Transform3f transform = Transform3f::Identity();
    transform.Position = position;

    World& world = Registry_.Components;
    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, LocalTransform{ transform });
    world.AddComponent(entity, CameraComponent{});
    world.AddComponent(entity, PersistentIdComponent{ MintPersistentId() });
    world.AddComponent(entity,
                       EntityNameComponent{ InlineString<64>(NextEntityName("Camera")) });

    Entities.push_back(entity);
    ++MembershipVersion_;
    return entity;
}

EntityId EditorScene::CreateEntity(Vec3d position)
{
    return CreateEntity(Transform3f::Translation(position), "Entity");
}

EntityId EditorScene::CreateEntity(const Transform3f& transform, std::string_view name)
{
    World& world = Registry_.Components;
    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, LocalTransform{ transform });
    world.AddComponent(entity, PersistentIdComponent{ MintPersistentId() });
    world.AddComponent(entity,
                       EntityNameComponent{ InlineString<64>(NextEntityName(name)) });

    Entities.push_back(entity);
    ++MembershipVersion_;
    return entity;
}

std::string EditorScene::NextEntityName(
    std::string_view base, const std::unordered_set<std::string>* alsoTaken) const
{
    // The suffix must survive InlineString<64>'s silent truncation, or two
    // long candidates could collapse into the same stored name. 63 usable
    // chars minus room for " " and a generous suffix.
    constexpr std::size_t kMaxBase = 63 - 12;
    if (base.size() > kMaxBase)
        base = base.substr(0, kMaxBase);

    std::unordered_set<std::string> taken;
    const World& world = Registry_.Components;
    for (EntityId entity : Entities)
        if (const auto* name = world.TryGet<EntityNameComponent>(entity))
            taken.emplace(name->Value.View());

    const auto isFree = [&](const std::string& candidate)
    {
        return !taken.contains(candidate)
            && (alsoTaken == nullptr || !alsoTaken->contains(candidate));
    };

    std::string candidate(base);
    if (isFree(candidate))
        return candidate;
    for (int suffix = 1;; ++suffix)
    {
        candidate = std::string(base) + " " + std::to_string(suffix);
        if (isFree(candidate))
            return candidate;
    }
}

PersistentEntityId EditorScene::MintPersistentId()
{
    while (true)
    {
        const uint64_t value = IdRng_.Next() & ~PersistentEntityIdRuntimeBit;
        if (value != 0 && TakenIds_.insert(value).second)
            return PersistentEntityId{ value };
    }
}

bool EditorScene::EnsurePersistentId(EntityId entity)
{
    World& world = Registry_.Components;
    PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(entity);
    auto* index = world.TryGetResource<PersistentEntityIndex>();

    if (id != nullptr && IsAuthoredPersistentEntityId(id->Id))
    {
        // A successful insert means the id was genuinely free and the entity
        // keeps it. A failed insert usually means another tracked entity holds
        // the value -- but an id this document minted FOR this entity is
        // reserved in TakenIds_ before the entity exists, so ownership is
        // settled by the index: the component's own registration ran when the
        // component was added, and if the id resolves to this entity, the
        // reservation is this entity's.
        if (TakenIds_.insert(id->Id.Value).second)
            return false;
        if (index != nullptr && index->TryResolve(id->Id) == entity)
            return false;
    }

    const PersistentEntityId minted = MintPersistentId();
    if (id != nullptr)
    {
        // Through the index, or the old registration would keep resolving an
        // id this entity no longer carries.
        if (index != nullptr)
            index->Unregister(id->Id, entity, world.GetEntityPartition(entity));
        id->Id = minted;
        if (index != nullptr)
            (void)index->Register(minted, entity, world.GetEntityPartition(entity));
    }
    else
    {
        world.AddComponent(entity, PersistentIdComponent{ minted });
    }
    return true;
}

bool EditorScene::ValidateIdentities(std::string* error) const
{
    const World& world = Registry_.Components;
    const auto fail = [error](std::string message)
    {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };

    std::unordered_set<uint64_t> seen;
    seen.reserve(Entities.size());
    for (EntityId entity : Entities)
    {
        const auto* id = world.TryGet<PersistentIdComponent>(entity);
        if (id == nullptr || !id->Id.IsValid())
            return fail("an entity has no persistent identity");
        if (!IsAuthoredPersistentEntityId(id->Id))
            return fail("persistent entity id " + PersistentEntityIdToString(id->Id)
                + " uses the reserved runtime namespace");
        if (!seen.insert(id->Id.Value).second)
            return fail("persistent entity id " + PersistentEntityIdToString(id->Id)
                + " is held by two entities");
    }
    return true;
}

EntityId EditorScene::GetParent(EntityId entity) const
{
    const Parent* parent = Registry_.Components.TryGet<Parent>(entity);
    return parent != nullptr ? parent->Entity : EntityId{};
}

bool EditorScene::IsAncestorOf(EntityId ancestor, EntityId entity) const
{
    if (!ancestor.IsValid())
        return false;

    // Bounded by the entity count so damaged parentage (a cycle that predates
    // the SetParent guard, or a stale id) walks off the end instead of forever.
    std::size_t remaining = Entities.size();
    for (EntityId current = GetParent(entity);
         current.IsValid() && remaining > 0;
         current = GetParent(current), --remaining)
    {
        if (current == ancestor)
            return true;
    }
    return false;
}

bool EditorScene::SetParent(EntityId child, EntityId parent)
{
    World& world = Registry_.Components;
    if (!world.IsAlive(child))
        return false;

    if (!parent.IsValid())
    {
        if (world.TryGet<Parent>(child) != nullptr)
            world.RemoveComponent<Parent>(child);
        return true;
    }

    if (!world.IsAlive(parent) || parent == child || IsAncestorOf(child, parent))
        return false;

    if (Parent* existing = world.TryGet<Parent>(child))
        existing->Entity = parent;
    else
        world.AddComponent(child, Parent{ parent });
    return true;
}

std::vector<EntityId> EditorScene::ChildrenOf(EntityId parent) const
{
    std::vector<EntityId> children;
    if (parent.IsValid())
        for (EntityId candidate : Entities)
            if (GetParent(candidate) == parent)
                children.push_back(candidate);
    return children;
}

void EditorScene::CollectSubtree(EntityId root, std::vector<EntityId>& out) const
{
    if (!Registry_.Components.IsAlive(root))
        return;

    // Breadth-first over the tracked list. Quadratic in scene size for a deep
    // tree, but subtree operations are user gestures over editor-scale scenes,
    // not a per-frame path.
    const std::size_t first = out.size();
    out.push_back(root);
    for (std::size_t cursor = first; cursor < out.size(); ++cursor)
    {
        const std::vector<EntityId> children = ChildrenOf(out[cursor]);
        out.insert(out.end(), children.begin(), children.end());
    }
}

void EditorScene::DestroySubtree(EntityId root)
{
    std::vector<EntityId> subtree;
    CollectSubtree(root, subtree);
    for (auto it = subtree.rbegin(); it != subtree.rend(); ++it)
        DestroyEntity(*it);
}

void EditorScene::RefreshDerivedTransforms()
{
    World& world = Registry_.Components;
    if (!world.IsRegistered<LocalTransform>() || !world.IsRegistered<WorldTransform>())
        return;

    // Change detection compares column versions against the frame counter, and
    // an edit made in the same frame as the sweep that must observe it is
    // invisible to that comparison (TransformPropagation.cpp spells this out).
    // Each refresh is therefore one frame of the document's world; it is also
    // what moves the sweeps off their frame-zero full-sweep fallback.
    world.AdvanceFrame();

    // Authoring builds an entity component by component, so it arrives carrying
    // a local transform and no derived column. Seeding here rather than in each
    // creation path keeps the pairing under one owner and covers the routes that
    // do not go through Create* at all -- a restored snapshot, a loaded file, a
    // recipe. Once an entity is seeded this costs one lookup and nothing else.
    // Read through const: a mutable lookup marks the column written, which
    // would read as every entity moving and defeat incremental propagation.
    const World& reading = world;
    for (EntityId entity : Entities)
    {
        if (reading.TryGet<LocalTransform>(entity) != nullptr
            && reading.TryGet<WorldTransform>(entity) == nullptr)
        {
            SeedDerivedWorldTransform(world, entity);
        }
    }

    PropagateTransforms(world);

    // Writes made later in the frame of the last check carry that frame's
    // number, so the comparison starts one frame back.
    bool moved = false;
    Query<Changed<WorldTransform>>(world).ForEachChunk([&moved](auto&) { moved = true; },
                                   TransformsCheckedAt_ > 0 ? TransformsCheckedAt_ - 1 : 0);
    TransformsCheckedAt_ = world.CurrentFrame();
    if (moved)
        ++TransformVersion_;
    PlacementFacts_.Refresh();
}

void EditorScene::DestroyEntity(EntityId entity)
{
    World& world = Registry_.Components;
    if (!world.IsAlive(entity))
        return;
    Volumes_.Forget(entity);

    // Free the brush's sidecar mesh, unless another entity still shares it (an
    // instanced brush: several entities carry the same BrushId, live or dormant).
    // DestroyEntity is the single destruction path, including undo.
    const auto sharedElsewhere = [&](BrushId id)
    {
        for (EntityId other : Entities)
        {
            if (other == entity)
                continue;
            if (const BrushComponent* b = world.TryGet<BrushComponent>(other); b != nullptr && b->Id == id)
                return true;
            if (const BakedBrushComponent* bb = world.TryGet<BakedBrushComponent>(other);
                bb != nullptr && bb->Source == id)
                return true;
        }
        return false;
    };
    if (const BrushComponent* brush = world.TryGet<BrushComponent>(entity))
    {
        if (!sharedElsewhere(brush->Id))
            BrushMeshes.Destroy(brush->Id);
    }
    if (const BakedBrushComponent* baked = world.TryGet<BakedBrushComponent>(entity))
    {
        if (!sharedElsewhere(baked->Source))
            BrushMeshes.Destroy(baked->Source);
    }

    // A destroyed parent hands its children to their grandparent (or the root)
    // at their current world position, so deleting one entity never teleports
    // or strands a branch. Deleting a branch on purpose is DestroySubtree,
    // which reaches here with no children left to adopt.
    const EntityId grandparent = GetParent(entity);
    for (EntityId candidate : ChildrenOf(entity))
    {
        const Transform3f held = ::ComposeWorldTransform(Registry_.Components, candidate);
        (void)SetParent(candidate, grandparent);
        SetWorldTransform(candidate, held);
    }

    // Release the id while the component still exists. Undo of a delete restores
    // the snapshot's id, which only works because destruction frees it here.
    if (const auto* id = world.TryGet<PersistentIdComponent>(entity))
        TakenIds_.erase(id->Id.Value);

    // Flags go with the identity: the id was released above, so a later mint
    // may hand it out again, and a lingering flag would attach to that
    // stranger. (An undo-restored entity gets its flags back from the
    // snapshot, not from here.)
    HiddenEntities.erase(FlagKeyOf(entity));
    LockedEntities.erase(FlagKeyOf(entity));

    world.DestroyEntity(entity);
    std::erase(Entities, entity);
    Cuts_.Forget(entity);
    ++MembershipVersion_;
}

void EditorScene::TrackEntity(EntityId entity)
{
    // Adopt an entity created outside the Create* helpers (a restored deletion)
    // into the tracked list, without the full-list reorder SyncFromRegistry does.
    // Re-adopting a tracked entity must stay a no-op: its id is already indexed,
    // and running the identity check again would read that as a duplicate.
    if (std::find(Entities.begin(), Entities.end(), entity) != Entities.end())
        return;

    // Identity is settled at adoption, before the entity counts as tracked, so
    // every route into the scene lands here exactly once: a restored snapshot
    // keeps its id when nothing live holds it, and an entity assembled directly
    // in the registry gets one it never minted for itself.
    (void)EnsurePersistentId(entity);
    Entities.push_back(entity);
    ++MembershipVersion_;
}

void EditorScene::SetTransform(EntityId entity, const Transform3f& transform)
{
    if (LocalTransform* local = Registry_.Components.TryGet<LocalTransform>(entity))
    {
        local->Value = transform;
        // The refresh only finds moved the entities it had placed before; one
        // placed since reads as moved at once.
        ++TransformVersion_;
    }
}

void EditorScene::SetWorldTransform(EntityId entity, const Transform3f& world)
{
    const EntityId parent = GetParent(entity);
    if (!parent.IsValid())
    {
        SetTransform(entity, world);
        return;
    }

    // The exact inverse of the parent-times-child composition transform
    // propagation applies, so a value placed here reads back unchanged. The
    // frame is composed live rather than read from the derived component,
    // which can be a refresh behind the mutation being made.
    const Transform3f frame = ::ComposeWorldTransform(Registry_.Components, parent);
    Transform3f local;
    local.Position = frame.InverseTransformPoint(world.Position);
    local.Rotation = frame.Rotation.Conjugate() * world.Rotation;
    local.Scale = Vec3d(
        frame.Scale.X != 0.0f ? world.Scale.X / frame.Scale.X : world.Scale.X,
        frame.Scale.Y != 0.0f ? world.Scale.Y / frame.Scale.Y : world.Scale.Y,
        frame.Scale.Z != 0.0f ? world.Scale.Z / frame.Scale.Z : world.Scale.Z);
    SetTransform(entity, local);
}

void EditorScene::SetBrushHalfExtents(EntityId entity, Vec3d halfExtents)
{
    SetBrushMesh(entity, BrushOps::MakeBox(halfExtents));
}

void EditorScene::SetBrushMesh(EntityId entity, BrushMesh mesh)
{
    if (const BrushComponent* brush = Registry_.Components.TryGet<BrushComponent>(entity))
        BrushMeshes.Set(brush->Id, std::move(mesh));
}

void EditorScene::SetBrushModifiers(EntityId entity, BrushModifierStack modifiers)
{
    if (const BrushComponent* brush = Registry_.Components.TryGet<BrushComponent>(entity))
        BrushMeshes.SetModifiers(brush->Id, std::move(modifiers));
}

void EditorScene::SetBrushRecord(EntityId entity, const BrushRecord& record)
{
    if (const BrushComponent* brush = Registry_.Components.TryGet<BrushComponent>(entity))
        BrushMeshes.Set(brush->Id, record);
}

BrushId EditorScene::BrushRecordIdOf(EntityId entity) const
{
    const World& world = Registry_.Components;
    if (const BrushComponent* brush = world.TryGet<BrushComponent>(entity))
        return brush->Id;
    if (const BakedBrushComponent* baked = world.TryGet<BakedBrushComponent>(entity))
        return baked->Source;
    return {};
}

const BrushModifierStack* EditorScene::TryGetBrushModifiers(EntityId entity) const
{
    const BrushComponent* brush = TryGetBrush(entity);
    return brush != nullptr ? BrushMeshes.FindModifiers(brush->Id) : nullptr;
}

const BrushEvaluated* EditorScene::TryGetBrushPieces(EntityId entity) const
{
    return TryGetBrushPieces(entity, InteractivePolicy_);
}

const BrushEvaluated* EditorScene::TryGetBrushPieces(EntityId entity,
                                                     const BrushEvaluationPolicy& policy) const
{
    const BrushId id = BrushRecordIdOf(entity);
    if (!id.IsValid())
        return nullptr;
    if (RoleOf(entity) == BrushRole::Volume)
        return Volumes_.Evaluate(*this, entity, policy);
    const BrushEvaluated* uncut = BrushMeshes.Evaluated(id, policy);
    if (uncut == nullptr || TryGetBrush(entity) == nullptr)
        return uncut;
    return Cuts_.Evaluate(*this, entity, *uncut, policy);
}

bool EditorScene::SharesRecordEvaluation(EntityId entity) const
{
    const BrushId id = BrushRecordIdOf(entity);
    return id.IsValid() && TryGetBrushPieces(entity) == BrushMeshes.Evaluated(id, InteractivePolicy_);
}

void EditorScene::Clear()
{
    World& world = Registry_.Components;
    for (EntityId entity : world.GetAliveEntities())
        world.DestroyEntity(entity);
    Entities.clear();
    ++MembershipVersion_;
    TakenIds_.clear();
    BrushMeshes.Clear();
    Volumes_.Clear();
    Cuts_.Clear();
    PlacementFacts_.Clear();
    HiddenEntities.clear();
    LockedEntities.clear();
}

bool EditorScene::SetEntityOrder(std::span<const EntityId> order)
{
    if (order.size() != Entities.size())
        return false;
    std::unordered_set<EntityId, EntityIdHash> current(Entities.begin(),
                                                       Entities.end());
    for (EntityId entity : order)
        if (current.erase(entity) == 0)
            return false;
    Entities.assign(order.begin(), order.end());
    return true;
}

void EditorScene::SyncFromRegistry()
{
    World& world = Registry_.Components;
    Entities = world.GetAliveEntities();
    ++MembershipVersion_;

    // The registry changed underneath the scene (a load, or the rollback of a
    // failed one), so the index is rebuilt from what the entities actually
    // carry. Malformed identity is not this function's business: a load reports
    // it through ValidateIdentities and fails.
    TakenIds_.clear();
    TakenIds_.reserve(Entities.size());
    for (EntityId entity : Entities)
        if (const auto* id = world.TryGet<PersistentIdComponent>(entity))
            if (id->Id.IsValid())
                TakenIds_.insert(id->Id.Value);
}

bool EditorScene::HasEntity(EntityId entity) const
{
    return Registry_.Components.IsAlive(entity);
}

uint32_t EditorScene::GetEntityCount() const
{
    return static_cast<uint32_t>(Entities.size());
}

std::span<const EntityId> EditorScene::GetAllEntities() const
{
    return Entities;
}

const Transform3f* EditorScene::TryGetLocalTransform(EntityId entity) const
{
    const World& world = Registry_.Components;
    const LocalTransform* local = world.TryGet<LocalTransform>(entity);
    return local != nullptr ? &local->Value : nullptr;
}

const Transform3f* EditorScene::TryGetWorldTransform(EntityId entity) const
{
    const World& world = Registry_.Components;
    if (const WorldTransform* derived = world.TryGet<WorldTransform>(entity))
        return &derived->Value;
    return TryGetLocalTransform(entity);
}

const BrushComponent* EditorScene::TryGetBrush(EntityId entity) const
{
    const World& world = Registry_.Components;
    return world.TryGet<BrushComponent>(entity);
}

const BrushMesh* EditorScene::TryGetBrushMesh(EntityId entity) const
{
    const BrushRecord* record = TryGetBrushRecord(entity);
    return record != nullptr ? &record->Mesh : nullptr;
}

const BrushRecord* EditorScene::TryGetBrushRecord(EntityId entity) const
{
    const BrushComponent* brush = TryGetBrush(entity);
    return brush != nullptr ? BrushMeshes.FindRecord(brush->Id) : nullptr;
}

const BakedBrushComponent* EditorScene::TryGetBakedBrush(EntityId entity) const
{
    const World& world = Registry_.Components;
    return world.TryGet<BakedBrushComponent>(entity);
}

const BrushMesh* EditorScene::TryGetDormantBrushMesh(EntityId entity) const
{
    const BakedBrushComponent* baked = TryGetBakedBrush(entity);
    return baked != nullptr ? BrushMeshes.Find(baked->Source) : nullptr;
}

bool EditorScene::IsBrushInstanced(EntityId entity) const
{
    const World& world = Registry_.Components;
    BrushId id{};
    if (const BrushComponent* brush = world.TryGet<BrushComponent>(entity))
        id = brush->Id;
    else if (const BakedBrushComponent* baked = world.TryGet<BakedBrushComponent>(entity))
        id = baked->Source;
    else
        return false;

    for (EntityId other : Entities)
    {
        if (other == entity)
            continue;
        if (const BrushComponent* b = world.TryGet<BrushComponent>(other); b != nullptr && b->Id == id)
            return true;
        if (const BakedBrushComponent* bb = world.TryGet<BakedBrushComponent>(other);
            bb != nullptr && bb->Source == id)
            return true;
    }
    return false;
}

const CameraComponent* EditorScene::TryGetCamera(EntityId entity) const
{
    const World& world = Registry_.Components;
    return world.TryGet<CameraComponent>(entity);
}

std::optional<Aabb3d> EditorScene::SourceWorldBounds(EntityId entity) const
{
    if (const std::optional<Aabb3d> live = PlacementFacts_.GetSourceBounds(entity))
        return live;
    // A baked brush keeps its shape as a dormant source; it has no live record
    // and so no placement facts.
    const BrushMesh* mesh = TryGetDormantBrushMesh(entity);
    const Transform3f* transform = TryGetWorldTransform(entity);
    if (mesh == nullptr || transform == nullptr || mesh->Vertices.empty())
        return std::nullopt;
    return BrushWorldBounds(*mesh, *transform);
}

std::optional<Aabb3d> EditorScene::EvaluatedWorldBounds(EntityId entity) const
{
    if (const std::optional<Aabb3d> live = PlacementFacts_.GetEntityBounds(entity))
        return live;
    // Dormant sources evaluate too (their record is still in the store), but
    // carry no placement facts; a baked brush is bounded by its source.
    return SourceWorldBounds(entity);
}

std::optional<Aabb3d> EditorScene::SelectionWorldBounds(std::span<const SelectableRef> selection) const
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const SelectableRef& ref : selection)
    {
        if (!ref.Entity.IsValid())
            continue;
        if (const std::optional<Aabb3d> entityBounds = EvaluatedWorldBounds(ref.Entity))
            bounds.ExpandToInclude(*entityBounds);
        else if (const Transform3f* transform = TryGetWorldTransform(ref.Entity))
            bounds.ExpandToInclude(transform->Position);
    }
    return bounds.IsValid() ? std::optional<Aabb3d>(bounds) : std::nullopt;
}

Registry& EditorScene::GetRegistry()
{
    return Registry_;
}

const Registry& EditorScene::GetRegistry() const
{
    return Registry_;
}

PersistentEntityId EditorScene::PersistentIdOf(EntityId entity) const
{
    const auto* id = Registry_.Components.TryGet<PersistentIdComponent>(entity);
    return id != nullptr ? id->Id : PersistentEntityId{};
}

EntityId EditorScene::EntityWithPersistentId(PersistentEntityId id) const
{
    const auto* index = Registry_.Components.TryGetResource<PersistentEntityIndex>();
    return index != nullptr ? index->TryResolve(id) : EntityId{};
}

std::uint64_t EditorScene::FlagKeyOf(EntityId entity) const
{
    return PersistentIdOf(entity).Value;
}

bool EditorScene::IsEntityVisible(EntityId entity) const
{
    const std::uint64_t key = FlagKeyOf(entity);
    return key == 0 || !HiddenEntities.contains(key);
}

BrushRole EditorScene::RoleOf(EntityId entity) const
{
    if (Registry_.Components.HasComponent<BrushVolume>(entity))
        return BrushRole::Volume;
    if (!IsCutter(entity))
        return BrushRole::Solid;
    const BrushRecord* record = TryGetBrushRecord(entity);
    return record != nullptr && record->FacesInward ? BrushRole::Solid : BrushRole::Volume;
}

bool EditorScene::IsCutter(EntityId entity) const
{
    const BrushModifierStack* stack = TryGetBrushModifiers(entity);
    return stack != nullptr && BrushStackSubtracts(*stack);
}

bool EditorScene::IsEntityEffectivelyVisible(EntityId entity) const
{
    if (!IsEntityVisible(entity))
        return false;
    std::size_t remaining = Entities.size();
    for (EntityId parent = GetParent(entity);
         parent.IsValid() && remaining > 0;
         parent = GetParent(parent), --remaining)
    {
        if (!IsEntityVisible(parent))
            return false;
    }
    return true;
}

bool EditorScene::IsEntityEffectivelyLocked(EntityId entity) const
{
    if (IsEntityLocked(entity))
        return true;
    std::size_t remaining = Entities.size();
    for (EntityId parent = GetParent(entity);
         parent.IsValid() && remaining > 0;
         parent = GetParent(parent), --remaining)
    {
        if (IsEntityLocked(parent))
            return true;
    }
    return false;
}

bool EditorScene::IsEntityLocked(EntityId entity) const
{
    const std::uint64_t key = FlagKeyOf(entity);
    return key != 0 && LockedEntities.contains(key);
}

void EditorScene::SetEntityVisible(EntityId entity, bool visible)
{
    const std::uint64_t key = FlagKeyOf(entity);
    if (key == 0)
        return;
    const bool changed = visible ? HiddenEntities.erase(key) > 0 : HiddenEntities.insert(key).second;
    if (changed)
        ++VisibilityVersion_;
}

void EditorScene::SetEntityLocked(EntityId entity, bool locked)
{
    const std::uint64_t key = FlagKeyOf(entity);
    if (key == 0)
        return;
    if (locked)
        LockedEntities.insert(key);
    else
        LockedEntities.erase(key);
}
