#include <physics/RigidBodyBinding.h>

#include "DrawnBetweenTicks.h"
#include "EntityPose.h"

#include <algorithm>
#include <cassert>
#include <optional>
#include <utility>

#include <ecs/CommandBuffer.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/BodyFollowing.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

namespace
{
// No version a world reaches: the next sync looks for what was added.
constexpr uint64_t kReconcileDue = ~uint64_t{ 0 };

CollisionLayer DeriveLayer(BodyMotion motion, bool isTrigger)
{
    if (isTrigger)
        return CollisionLayer::Trigger;
    return motion == BodyMotion::Static
        ? CollisionLayer::Static
        : CollisionLayer::Moving;
}

BodyTransform InParentFrame(const World& world, EntityId entity, const BodyTransform& pose)
{
    if (!world.IsRegistered<Parent>() || !world.IsRegistered<WorldTransform>())
        return pose;
    const Parent* parent = world.TryGet<Parent>(entity);
    const WorldTransform* frame = parent != nullptr ? world.TryGet<WorldTransform>(parent->Entity) : nullptr;
    if (frame == nullptr)
        return pose;
    return BodyTransform{ frame->Value.InverseTransformPoint(pose.Position),
                          (frame->Value.Rotation.Conjugate() * pose.Rotation).Normalized() };
}

void DrawWhatMoves(const World& world, CommandBuffer& commands, EntityId entity, BodyMotion motion)
{
    if (motion != BodyMotion::Static)
        DrawBetweenTicks(world, commands, entity);
}

void PullDynamicState(const PhysicsWorld& simulation, const World& world, EntityId entity, PhysicsBodyId id,
                      LocalTransform& transform, RigidBody& body)
{
    const bool awake = simulation.IsBodyActive(id);
    if (!awake && body.Asleep)
        return;
    const BodyTransform pose = InParentFrame(world, entity, simulation.GetBodyTransform(id));
    transform.Value.Position = pose.Position;
    transform.Value.Rotation = pose.Rotation;
    body.LinearVelocity = awake ? simulation.GetLinearVelocity(id) : Vec3d::Zero();
    body.AngularVelocity = awake ? simulation.GetAngularVelocity(id) : Vec3d::Zero();
    body.Asleep = !awake;
}

// All that a body is made from but where it is and how it moves.
struct BodySource
{
    Collider Volume;
    std::optional<RigidBody> Body{};
    Vec3d Scale = Vec3d::One();
    Vec3d Up = Vec3d::Up();
    CollisionFilter Collision{};
    bool Followed = false; // physics/BodyFollowing.h

    [[nodiscard]] BodyMotion Motion() const { return Body ? Body->Motion : BodyMotion::Static; }
    [[nodiscard]] BodyMotion MotionHere() const { return Followed ? BodyMotion::Kinematic : Motion(); }
    friend bool operator==(const BodySource&, const BodySource&) = default;
};

// Without the body's state, and what only the fluid reads.
RigidBody SettingsOf(RigidBody body)
{
    body.LinearVelocity = Vec3d::Zero();
    body.AngularVelocity = Vec3d::Zero();
    body.Asleep = false;
    body.Buoyancy = kDefaultBodyBuoyancy;
    return body;
}

// What the body has when its collider names no profile. Fluid is the sensor that debris has to meet, to float.
CollisionFilter DerivedCollision(const World& world, EntityId entity, const BodySource& source)
{
    if (source.Body && IsDebris(*source.Body))
        return kDebrisCollision;
    const bool isFluid = world.TryGetIfRegistered<FluidVolume>(entity) != nullptr;
    return source.Volume.IsTrigger && !isFluid ? DefaultSensorFilter(source.Motion())
                                               : DefaultCollisionFilter(source.Motion());
}

BodySource SourceOf(const World& world, EntityId entity)
{
    BodySource source{ .Volume = *world.TryGet<Collider>(entity), .Scale = PlaceOf(world, entity).Scale };
    if (const RigidBody* body = world.TryGet<RigidBody>(entity))
    {
        source.Body = SettingsOf(*body);
        source.Up = UpOf(GravityFrameOfRoot(world, entity));
        source.Followed = IsFollowedHere(world, entity, *body);
    }
    source.Collision =
        CollisionProfilesOf(world).FilterOr(source.Volume.Profile, DerivedCollision(world, entity, source));
    return source;
}

// Whether `made` differs from `wanted` only in what ApplySettings sets.
bool CanKeepBody(BodySource made, const BodySource& wanted)
{
    made.Volume.Friction = wanted.Volume.Friction;
    made.Volume.Restitution = wanted.Volume.Restitution;
    made.Volume.Profile = wanted.Volume.Profile;
    made.Collision = wanted.Collision;
    made.Up = wanted.Up;
    if (made.Body && wanted.Body)
    {
        made.Body->GravityScale = wanted.Body->GravityScale;
        made.Body->MotionQuality = wanted.Body->MotionQuality;
    }
    return made == wanted;
}

void ApplySettings(PhysicsWorld& simulation, PhysicsBodyId id, const BodySource& made, const BodySource& wanted)
{
    simulation.SetFriction(id, wanted.Volume.Friction);
    simulation.SetRestitution(id, wanted.Volume.Restitution);
    simulation.SetCollisionFilter(id, wanted.Collision);
    if (wanted.MotionHere() != BodyMotion::Dynamic)
        return;
    simulation.SetMotionQuality(id, wanted.Body->MotionQuality);
    simulation.SetBodyGravity(id, wanted.Body->GravityScale, wanted.Up);
    if (made.Body->GravityScale != wanted.Body->GravityScale || made.Up != wanted.Up)
        simulation.WakeBody(id);
}

struct BodyStart
{
    BodyTransform Pose;
    Vec3d LinearVelocity = Vec3d::Zero();
    Vec3d AngularVelocity = Vec3d::Zero();
    bool Asleep = false;
};

BodyStart StartOfEntity(const World& world, EntityId entity)
{
    BodyStart start{ .Pose = ReadPose(world, entity) };
    const RigidBody* body = world.TryGet<RigidBody>(entity);
    if (body == nullptr)
        return start;
    start.Asleep = body->Asleep;
    if (MotionHere(world, entity, *body) == BodyMotion::Dynamic && !body->Asleep)
    {
        start.LinearVelocity = body->LinearVelocity;
        start.AngularVelocity = body->AngularVelocity;
    }
    return start;
}

BodyStart StartOfBody(const PhysicsWorld& simulation, PhysicsBodyId id)
{
    return { .Pose = simulation.GetBodyTransform(id),
             .LinearVelocity = simulation.GetLinearVelocity(id),
             .AngularVelocity = simulation.GetAngularVelocity(id) };
}

PhysicsBodyId AddBody(PhysicsWorld& simulation, EntityId entity, const BodySource& source, const BodyStart& start)
{
    const Collider& collider = source.Volume;
    const BodyMotion motion = source.Motion();

    BodyDesc desc;
    // The body carries no scale; its shape takes the entity's instead.
    desc.Shape = ScaledCollisionShape(collider.Shape, source.Scale);
    desc.MeshShape = collider.Mesh;
    desc.Position = start.Pose.Position;
    desc.Rotation = start.Pose.Rotation;
    desc.Motion = source.MotionHere();
    desc.IsFollowed = source.Followed;
    desc.Layer = DeriveLayer(motion, collider.IsTrigger);
    desc.IsTrigger = collider.IsTrigger;
    desc.Collision = source.Collision;
    desc.Friction = collider.Friction;
    desc.Restitution = collider.Restitution;
    desc.SurfaceKind = collider.SurfaceKind;
    desc.UserData = PackEntity(entity);
    desc.StartAsleep = start.Asleep;
    if (source.Body)
    {
        desc.Mass = source.Body->Mass;
        desc.GravityScale = source.Body->GravityScale;
        desc.Up = source.Up;
        desc.LinearDamping = source.Body->LinearDamping;
        desc.AngularDamping = source.Body->AngularDamping;
        desc.MotionQuality = source.Body->MotionQuality;
        desc.MaxSpeed = source.Body->MaxSpeed;
        desc.CenterOfMassOffset =
            Transform3f({}, Quatf::Identity(), source.Scale).TransformVector(source.Body->CenterOfMassOffset);
    }

    const PhysicsBodyId id = simulation.AddBody(desc);
    if (id.IsValid() && motion != BodyMotion::Static && !start.Asleep)
    {
        simulation.SetLinearVelocity(id, start.LinearVelocity);
        simulation.SetAngularVelocity(id, start.AngularVelocity);
    }
    return id;
}

} // namespace

struct RigidBodyBinding::BodyRecord
{
    EntityId Entity;
    PhysicsBodyId Body;
    BodySource Made;
};

struct RigidBodyBinding::SceneState
{
    explicit SceneState(World& world)
        : Commands(world)
        , KinematicPush(world)
        , DynamicPull(world)
        , SensorPush(world)
        , Colliders(world)
        , Moving(world)
        , ChangedColliders(world)
        , ChangedPlaces(world)
    {
        if (world.IsRegistered<WorldTransform>())
            ChangedWorldPlaces.emplace(world);
    }

    CommandBuffer Commands;
    Query<Read<LocalTransform>, Read<RigidBody>, Read<PhysicsBodyLink>>
        KinematicPush;
    Query<Write<LocalTransform>, Write<RigidBody>, Read<PhysicsBodyLink>>
        DynamicPull;
    Query<Read<LocalTransform>, Read<Collider>, Read<PhysicsBodyLink>> SensorPush;
    Query<With<Collider>> Colliders;
    Query<Read<Collider>, Read<RigidBody>, With<PhysicsBodyLink>> Moving;
    Query<Changed<Collider>> ChangedColliders;
    Query<Changed<LocalTransform>, With<Collider>, With<PhysicsBodyLink>, Without<RigidBody>> ChangedPlaces;
    std::optional<Query<Changed<WorldTransform>, With<Collider>, With<PhysicsBodyLink>, Without<RigidBody>>> ChangedWorldPlaces;
    StoragePartitionSet ActivePartitions;
    uint32_t LastFrame = 0;
    bool Refused = false; // a body made again, by the backend
    std::vector<EntityId> Touched; // scratch
    std::vector<BodyRecord> New;   // scratch
};

RigidBodyBinding::RigidBodyBinding(PhysicsWorld& world)
    : Simulation(&world)
{
}

RigidBodyBinding::~RigidBodyBinding()
{
    for (const BodyRecord& record : Owned)
        Simulation->RemoveBody(record.Body);
}

bool RigidBodyBinding::Ready(const World& world) const
{
    return world.IsRegistered<Collider>()
        && world.IsRegistered<RigidBody>()
        && world.IsRegistered<PhysicsBodyLink>()
        && world.IsRegistered<LocalTransform>();
}

RigidBodyBinding::SceneState& RigidBodyBinding::EnsureState(World& world)
{
    if (!State)
        State = std::make_unique<SceneState>(world);
    return *State;
}

RigidBodyBinding::Hands RigidBodyBinding::HandsNow(const World& world)
{
    const PredictedSimulation* ahead = world.TryGetResource<PredictedSimulation>();
    return { .HasAuthority = IsSimulationAuthority(world),
             .Predicted = ahead != nullptr ? ahead->Entity : EntityId{} };
}

size_t RigidBodyBinding::BodyCount() const
{
    return Owned.size();
}

// Every one is captured before any goes: removing a floor wakes what rests on it.
template <typename Leaves>
void RigidBodyBinding::ReleaseWhere(World& world, const Leaves& leaves)
{
    const auto firstLeaving =
        std::stable_partition(Owned.begin(), Owned.end(), [&](const BodyRecord& record) { return !leaves(record); });
    for (auto record = firstLeaving; record != Owned.end(); ++record)
    {
        if (!record->Body.IsValid() || !world.IsAlive(record->Entity))
            continue;
        RigidBody* body = world.TryGet<RigidBody>(record->Entity);
        LocalTransform* transform = world.TryGet<LocalTransform>(record->Entity);
        if (body != nullptr && transform != nullptr && body->Motion == BodyMotion::Dynamic && !record->Made.Followed)
            PullDynamicState(*Simulation, world, record->Entity, record->Body, *transform, *body);
    }
    for (auto record = firstLeaving; record != Owned.end(); ++record)
    {
        Simulation->RemoveBody(record->Body);
        ++BodySetChanges;
        if (world.IsAlive(record->Entity) && world.HasComponent<PhysicsBodyLink>(record->Entity))
            State->Commands.RemoveComponent<PhysicsBodyLink>(record->Entity);
    }
    Owned.erase(firstLeaving, Owned.end());
}

void RigidBodyBinding::CollectColliders(const StoragePartitionSet& partitions)
{
    State->Touched.clear();
    State->Colliders.ForEachChunkIn(partitions, [&](auto& view) {
        for (uint32_t row = 0; row < view.Count(); ++row)
            State->Touched.push_back(view.Entity(row));
    });
}

void RigidBodyBinding::CollectChanged(const World& world, const StoragePartitionSet& partitions)
{
    State->Touched.clear();
    // What was written in the frame of the last sync may have been written after it.
    const uint32_t reference = State->LastFrame - 1;
    const auto collect = [&](auto& query) {
        query.ForEachChunkIn(
            partitions,
            [&](auto& view) {
                for (uint32_t row = 0; row < view.Count(); ++row)
                    State->Touched.push_back(view.Entity(row));
            },
            reference);
    };
    collect(State->ChangedColliders);
    collect(State->ChangedPlaces);
    if (State->ChangedWorldPlaces)
        collect(*State->ChangedWorldPlaces);
    CollectChangedMoving(world, partitions);
}

// The pull writes these every step, so a write says nothing and their values are compared.
void RigidBodyBinding::CollectChangedMoving(const World& world, const StoragePartitionSet& partitions)
{
    auto record = Owned.begin();
    State->Moving.ForEachChunkIn(partitions, [&](auto& view) {
        const auto colliders = view.template Read<Collider>();
        const auto bodies = view.template Read<RigidBody>();
        const auto locals = view.template TryRead<LocalTransform>();
        const auto worlds = view.template TryRead<WorldTransform>();
        const auto frames = view.template TryRead<GravityFrame>();
        const bool areChildren = !view.template TryRead<Parent>().empty();
        for (uint32_t row = 0; row < view.Count(); ++row)
        {
            const EntityId entity = view.Entity(row);
            // Neighbours in a chunk are mostly neighbours here.
            if (record == Owned.end() || record->Entity != entity)
                record = std::ranges::lower_bound(Owned, entity, {}, &BodyRecord::Entity);
            if (record == Owned.end() || record->Entity != entity)
                continue;
            const Vec3d scale = !worlds.empty() ? worlds[row].Value.Scale
                : !locals.empty()              ? locals[row].Value.Scale
                                               : Vec3d::One();
            const Vec3d up = UpOf(areChildren ? GravityFrameOfRoot(world, entity) : GravityFrameAt(frames, row));
            const BodySource& made = record->Made;
            if (made.Volume != colliders[row] || made.Scale != scale || made.Up != up
                || made.Body != SettingsOf(bodies[row]))
                State->Touched.push_back(entity);
            ++record;
        }
    });
}

void RigidBodyBinding::MatchTouched(World& world)
{
    std::vector<EntityId>& touched = State->Touched;
    std::ranges::sort(touched);
    const auto again = std::ranges::unique(touched);
    touched.erase(again.begin(), again.end());

    auto record = Owned.begin();
    for (const EntityId entity : touched)
    {
        record = std::ranges::lower_bound(record, Owned.end(), entity, {}, &BodyRecord::Entity);
        if (record != Owned.end() && record->Entity == entity)
            MatchBody(world, *record);
        else
            MakeBody(world, entity);
    }
    if (!State->New.empty())
    {
        WakeBodiesOverlappingNewSolids();
        Owned.insert(Owned.end(), State->New.begin(), State->New.end());
        State->New.clear();
        std::ranges::sort(Owned, {}, &BodyRecord::Entity);
    }
}

void RigidBodyBinding::MakeBody(const World& world, EntityId entity)
{
    const BodySource source = SourceOf(world, entity);
    const PhysicsBodyId id = AddBody(*Simulation, entity, source, StartOfEntity(world, entity));
    if (!id.IsValid())
        return;
    ++BodySetChanges;
    State->New.push_back({ entity, id, source });
    State->Commands.AddComponent<PhysicsBodyLink>(entity, PhysicsBodyLink{ id });
    DrawWhatMoves(world, State->Commands, entity, source.Motion());
}

// What was made with them stays as it was authored, so a room of sleeping props loads asleep.
void RigidBodyBinding::WakeBodiesOverlappingNewSolids()
{
    if (Owned.empty())
        return;
    std::vector<PhysicsBodyId> overlapping;
    for (const BodyRecord& made : State->New)
        if (!made.Made.Volume.IsTrigger && made.Made.MotionHere() != BodyMotion::Dynamic)
            Simulation->CollectLooseBodies(Simulation->GetWorldBounds(made.Body), overlapping);
    if (overlapping.empty())
        return;
    std::vector<PhysicsBodyId> madeNow;
    madeNow.reserve(State->New.size());
    for (const BodyRecord& made : State->New)
        madeNow.push_back(made.Body);
    std::ranges::sort(madeNow, {}, &PhysicsBodyId::Value);
    for (const PhysicsBodyId body : overlapping)
        if (!Simulation->IsBodyActive(body)
            && !std::ranges::binary_search(madeNow, body.Value, {}, &PhysicsBodyId::Value))
            Simulation->WakeBody(body);
}

void RigidBodyBinding::MatchBody(World& world, BodyRecord& record)
{
    const BodySource wanted = SourceOf(world, record.Entity);
    if (record.Made == wanted)
        return;
    const BodySource made = std::exchange(record.Made, wanted);
    if (CanKeepBody(made, wanted))
        ApplySettings(*Simulation, record.Body, made, wanted);
    else
        MakeAgain(world, record, made.Motion());
}

// A body that goes on moving the same way goes on from where it was, whichever machine simulates it now; any other starts
// from its entity.
void RigidBodyBinding::MakeAgain(World& world, BodyRecord& record, BodyMotion before)
{
    const BodyMotion motion = record.Made.Motion();
    const BodyStart start = motion == before && motion != BodyMotion::Static
        ? StartOfBody(*Simulation, record.Body)
        : StartOfEntity(world, record.Entity);
    Simulation->RemoveBody(record.Body);
    record.Body = AddBody(*Simulation, record.Entity, record.Made, start);
    ++BodySetChanges;
    if (!record.Body.IsValid())
    {
        State->Refused = true;
        return;
    }
    world.TryGet<PhysicsBodyLink>(record.Entity)->Body = record.Body;
    DrawWhatMoves(world, State->Commands, record.Entity, motion);
    if (!record.Made.Volume.IsTrigger)
        Simulation->WakeBodiesNear(Simulation->GetWorldBounds(record.Body));
}

void RigidBodyBinding::SyncBodies(World& world, const StoragePartitionSet& partitions)
{
    assert(!(world.IsRegistered<Collider>()
             && !world.IsRegistered<PhysicsBodyLink>())
           && "Collider registered without PhysicsBodyLink");

    if (!Ready(world))
        return;

    // Bodies exist only for entities in the active set, so only that set's structural churn can
    // change which there are. A spawn or despawn in a dormant zone leaves the full pass skipped.
    SceneState& state = EnsureState(world);
    const bool structural =
        world.StructuralVersion(partitions) != LastStructuralVersion || !(state.ActivePartitions == partitions);
    const Hands hands = HandsNow(world);
    const bool changedHands = std::exchange(LastHands, hands) != hands;
    if (structural)
        ++ReconcileCount;
    // A world whose frames nobody counts cannot say what was written.
    if (structural || changedHands || state.LastFrame == 0)
        CollectColliders(partitions);
    else
        CollectChanged(world, partitions);
    MatchTouched(world);
    if (std::exchange(state.Refused, false) || structural)
        ReleaseWhere(world, [&](const BodyRecord& record) {
            return !record.Body.IsValid() || !world.IsAlive(record.Entity)
                || !world.HasComponent<Collider>(record.Entity)
                || !partitions.Contains(world.GetEntityPartition(record.Entity));
        });
    state.Commands.Flush();
    state.ActivePartitions = partitions;
    state.LastFrame = world.CurrentFrame();
    // Re-read, as linking a body adds a component.
    LastStructuralVersion = world.StructuralVersion(partitions);
}

// Each falls by a scale of its own, and all of them the way their entity does.
void RigidBodyBinding::TurnGroupsToTheirUp(const World& world)
{
    for (std::size_t index = 0; index < Simulation->BodyGroupCount(); ++index)
    {
        const BodyGroup group = Simulation->BodyGroupAt(index);
        const EntityId entity = UnpackEntity(Simulation->GetUserData(group.Leader));
        if (!world.IsAlive(entity))
            continue;
        const Vec3d up = UpOf(GravityFrameOfRoot(world, entity));
        for (const PhysicsBodyId body : group.Bodies())
        {
            if (Simulation->GetUp(body) == up)
                continue;
            Simulation->SetBodyGravity(body, Simulation->GetGravityScale(body), up);
            Simulation->WakeBody(body);
        }
    }
}

void RigidBodyBinding::SyncToPhysics(
    World& world,
    const StoragePartitionSet& partitions,
    float dt)
{
    SyncBodies(world, partitions);
    TurnGroupsToTheirUp(world);
    if (!Ready(world))
        return;

    SceneState& state = *State;
    const World& readOnly = world;
    state.KinematicPush.ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto bodies = view.template Read<RigidBody>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId entity = view.Entity(index);
            if (MotionHere(readOnly, entity, bodies[index]) == BodyMotion::Kinematic)
            {
                const BodyTransform wanted = ReadPose(readOnly, entity);
                // Placed there, as by a replicated snap, and not moved.
                if (SnapsAtNextCapture(readOnly, entity))
                    Simulation->TeleportBody(links[index].Body, wanted.Position, wanted.Rotation);
                else
                    Simulation->MoveKinematicBody(links[index].Body, wanted.Position, wanted.Rotation, dt);
            }
        }
    });

    if (Simulation->SensorCount() == 0)
        return;
    state.SensorPush.ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto colliders = view.template Read<Collider>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            if (!colliders[index].IsTrigger)
                continue;
            const auto* body = readOnly.TryGet<RigidBody>(view.Entity(index));
            if (body != nullptr && body->Motion != BodyMotion::Static)
                continue;
            const BodyTransform wanted = ReadPose(readOnly, view.Entity(index));
            const BodyTransform current = Simulation->GetBodyTransform(links[index].Body);
            if (wanted.Position != current.Position || wanted.Rotation != current.Rotation)
                Simulation->SetBodyTransform(links[index].Body, wanted.Position, wanted.Rotation);
        }
    });
}

void RigidBodyBinding::SyncFromPhysics(
    World& world,
    const StoragePartitionSet& partitions)
{
    if (!Ready(world) || Owned.empty())
        return;

    SceneState& state = EnsureState(world);
    state.DynamicPull.ForEachChunkIn(partitions, [&](auto& view)
    {
        auto transforms = view.template Write<LocalTransform>();
        auto bodies = view.template Write<RigidBody>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            if (MotionHere(world, view.Entity(index), bodies[index]) == BodyMotion::Dynamic)
                PullDynamicState(*Simulation, world, view.Entity(index), links[index].Body, transforms[index],
                                 bodies[index]);
        }
    });
}

void RigidBodyBinding::EvictPartition(
    World& world,
    StoragePartitionId partition)
{
    // The flush below changes the version too, so a change waiting for the next sync is told apart now.
    const bool synced = State != nullptr && world.StructuralVersion(State->ActivePartitions) == LastStructuralVersion;
    if (State)
        State->ActivePartitions.Remove(partition);
    if (!Ready(world) || Owned.empty())
        return;

    SceneState& state = EnsureState(world);
    ReleaseWhere(world, [&](const BodyRecord& record) {
        return world.IsAlive(record.Entity) && world.GetEntityPartition(record.Entity) == partition;
    });
    state.Commands.Flush();
    LastStructuralVersion = synced ? world.StructuralVersion(state.ActivePartitions) : kReconcileDue;
}

const StoragePartitionSet& RigidBodyBinding::HeldPartitions() const
{
    static const StoragePartitionSet none;
    return State != nullptr ? State->ActivePartitions : none;
}

bool RigidBodyBinding::HoldsBodiesOf(StoragePartitionId partition) const
{
    return State != nullptr && State->ActivePartitions.Contains(partition);
}

void RigidBodyBinding::EvictAll(World& world)
{
    if (State)
        State->ActivePartitions.Clear();
    if (!Ready(world) || Owned.empty())
        return;

    SceneState& state = EnsureState(world);
    ReleaseWhere(world, [](const BodyRecord&) { return true; });
    state.Commands.Flush();
    state.ActivePartitions.Clear();
    LastStructuralVersion = world.StructuralVersion(state.ActivePartitions);
}
