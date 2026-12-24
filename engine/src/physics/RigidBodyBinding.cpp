#include <physics/RigidBodyBinding.h>

#include "DrawnBetweenTicks.h"
#include "EntityPose.h"

#include <cassert>
#include <cmath>
#include <utility>

#include <ecs/CommandBuffer.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/BodyFollowing.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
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

// It goes on as it was going when another machine simulated it.
void TakeOver(const PhysicsWorld& simulation, PhysicsBodyId id, RigidBody& body)
{
    body.LinearVelocity = simulation.GetLinearVelocity(id);
    body.AngularVelocity = simulation.GetAngularVelocity(id);
    body.Asleep = !simulation.IsBodyActive(id);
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

} // namespace

struct RigidBodyBinding::SceneState
{
    explicit SceneState(World& world)
        : Commands(world)
        , KinematicPush(world)
        , DynamicPull(world)
        , SensorPush(world)
    {
    }

    CommandBuffer Commands;
    Query<Read<LocalTransform>, Read<RigidBody>, Read<PhysicsBodyLink>>
        KinematicPush;
    Query<Write<LocalTransform>, Write<RigidBody>, Read<PhysicsBodyLink>>
        DynamicPull;
    Query<Read<LocalTransform>, Read<Collider>, Read<PhysicsBodyLink>> SensorPush;
    StoragePartitionSet ActivePartitions;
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

void RigidBodyBinding::CaptureDynamicState(
    World& world,
    const BodyRecord& record)
{
    if (!world.IsAlive(record.Entity))
        return;

    RigidBody* body = world.TryGet<RigidBody>(record.Entity);
    LocalTransform* transform =
        world.TryGet<LocalTransform>(record.Entity);
    if (body == nullptr || transform == nullptr || body->Motion != BodyMotion::Dynamic || record.Followed)
        return;

    PullDynamicState(*Simulation, world, record.Entity, record.Body, *transform, *body);
}

template <typename Predicate>
void RigidBodyBinding::LetGoWhere(World& world, SceneState& state, const Predicate& goes)
{
    for (const BodyRecord& record : Owned)
        if (goes(record))
            CaptureDynamicState(world, record);
    for (const BodyRecord& record : Owned)
    {
        if (!goes(record))
            continue;
        Simulation->RemoveBody(record.Body);
        if (world.IsAlive(record.Entity) && world.HasComponent<PhysicsBodyLink>(record.Entity))
            state.Commands.RemoveComponent<PhysicsBodyLink>(record.Entity);
        ++BodySetChanges;
    }
    std::erase_if(Owned, goes);
}

bool RigidBodyBinding::LetGoOfThoseInOtherHands(World& world, SceneState& state)
{
    const PredictedSimulation* const ahead = world.TryGetResource<PredictedSimulation>();
    const Hands now{ .HasAuthority = IsSimulationAuthority(world),
                     .Predicted = ahead != nullptr ? ahead->Entity : EntityId{} };
    if (std::exchange(LastHands, now) == now)
        return false;
    const World& readOnly = world;
    const auto changed = [&](const BodyRecord& record) {
        const RigidBody* body = readOnly.IsAlive(record.Entity) ? readOnly.TryGet<RigidBody>(record.Entity) : nullptr;
        return body != nullptr && record.Followed != IsFollowedHere(readOnly, record.Entity, *body);
    };
    for (const BodyRecord& record : Owned)
        if (record.Followed && changed(record))
            TakeOver(*Simulation, record.Body, *world.TryGet<RigidBody>(record.Entity));
    const uint64_t before = BodySetChanges;
    LetGoWhere(world, state, changed);
    state.Commands.Flush();
    return BodySetChanges != before;
}

void RigidBodyBinding::Reconcile(
    World& world,
    SceneState& state,
    const StoragePartitionSet& partitions)
{
    ++ReconcileCount;
    const World& readOnly = world;
    const CollisionProfiles& profiles = CollisionProfilesOf(readOnly);

    readOnly.ForEachComponent<Collider>(
        [&](EntityId entity, const Collider& collider)
    {
        if (!partitions.Contains(world.GetEntityPartition(entity))
            || world.HasComponent<PhysicsBodyLink>(entity))
        {
            return;
        }

        const RigidBody* body = readOnly.TryGet<RigidBody>(entity);
        const BodyMotion motion = body != nullptr
            ? body->Motion
            : BodyMotion::Static;
        const bool followed = body != nullptr && IsFollowedHere(readOnly, entity, *body);
        const Transform3f place = PlaceOf(readOnly, entity);

        BodyDesc desc;
        // The body carries no scale; its shape takes the entity's instead, read once here.
        desc.Shape = ScaledCollisionShape(collider.Shape, place.Scale);
        desc.MeshShape = collider.Mesh;
        const BodyTransform pose = ReadPose(readOnly, entity);
        desc.Position = pose.Position;
        desc.Rotation = pose.Rotation;
        desc.Motion = body != nullptr ? MotionHere(readOnly, entity, *body) : motion;
        desc.IsFollowed = followed;
        desc.Layer = DeriveLayer(motion, collider.IsTrigger);
        desc.IsTrigger = collider.IsTrigger;
        desc.Collision = profiles.FilterOr(collider.Profile, DefaultCollisionFilter(motion));
        desc.Friction = collider.Friction;
        desc.Restitution = collider.Restitution;
        desc.SurfaceKind = collider.SurfaceKind;
        desc.Mass = body != nullptr ? body->Mass : 1.0f;
        desc.UserData = PackEntity(entity);
        if (body != nullptr)
        {
            desc.GravityScale = body->GravityScale;
            desc.LinearDamping = body->LinearDamping;
            desc.AngularDamping = body->AngularDamping;
            desc.StartAsleep = body->Asleep;
            desc.MotionQuality = body->MotionQuality;
            desc.MaxSpeed = body->MaxSpeed;
            desc.CenterOfMassOffset = Transform3f({}, Quatf::Identity(), place.Scale).TransformVector(body->CenterOfMassOffset);
        }

        const PhysicsBodyId id = Simulation->AddBody(desc);
        if (!id.IsValid())
            return;

        Owned.push_back(BodyRecord{ entity, id, followed });
        ++BodySetChanges;
        if (desc.Motion == BodyMotion::Dynamic && !body->Asleep)
        {
            Simulation->SetLinearVelocity(
                id,
                body->LinearVelocity);
            Simulation->SetAngularVelocity(
                id,
                body->AngularVelocity);
        }
        state.Commands.AddComponent<PhysicsBodyLink>(
            entity,
            PhysicsBodyLink{ id });
        DrawWhatMoves(world, state.Commands, entity, motion);
    });

    LetGoWhere(world, state, [&](const BodyRecord& record) {
        return !world.IsAlive(record.Entity) || !world.HasComponent<Collider>(record.Entity)
            || !partitions.Contains(world.GetEntityPartition(record.Entity));
    });

    state.Commands.Flush();
    state.ActivePartitions = partitions;
}

void RigidBodyBinding::SyncToPhysics(
    World& world,
    const StoragePartitionSet& partitions,
    float dt)
{
    assert(!(world.IsRegistered<Collider>()
             && !world.IsRegistered<PhysicsBodyLink>())
           && "Collider registered without PhysicsBodyLink");

    if (!Ready(world))
        return;

    // Bodies exist only for entities in the active set, so only that set's
    // structural churn can change what needs binding. A spawn or despawn in a
    // dormant zone leaves this scan skipped. The version is re-read after
    // Reconcile because Reconcile's own PhysicsBodyLink writes bump it.
    SceneState& state = EnsureState(world);
    const bool handsChanged = LetGoOfThoseInOtherHands(world, state);
    if (handsChanged || world.StructuralVersion(partitions) != LastStructuralVersion
        || !(state.ActivePartitions == partitions))
    {
        Reconcile(world, state, partitions);
        LastStructuralVersion = world.StructuralVersion(partitions);
    }

    PushBodies(world, state, partitions, dt);
    if (Simulation->SensorCount() > 0)
        PushSensors(world, state, partitions);
}

void RigidBodyBinding::PushBodies(const World& readOnly, SceneState& state, const StoragePartitionSet& partitions,
                                  float dt)
{
    state.KinematicPush.ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto bodies = view.template Read<RigidBody>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId entity = view.Entity(index);
            const BodyMotion motion = MotionHere(readOnly, entity, bodies[index]);
            if (motion == BodyMotion::Kinematic)
            {
                const BodyTransform wanted = ReadPose(readOnly, entity);
                // Placed there, as by a replicated snap, and not moved.
                if (SnapsAtNextCapture(readOnly, entity))
                    Simulation->TeleportBody(links[index].Body, wanted.Position, wanted.Rotation);
                else
                    Simulation->MoveKinematicBody(links[index].Body, wanted.Position, wanted.Rotation, dt);
            }
            else if (motion == BodyMotion::Dynamic)
            {
                const float applied =
                    Simulation->GetGravityScale(links[index].Body);
                if (std::abs(applied - bodies[index].GravityScale)
                    > 1e-6f)
                {
                    Simulation->SetGravityScale(
                        links[index].Body,
                        bodies[index].GravityScale);
                    Simulation->WakeBody(links[index].Body);
                }
            }
        }
    });
}

void RigidBodyBinding::PushSensors(const World& readOnly, SceneState& state, const StoragePartitionSet& partitions)
{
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
    LetGoWhere(world, state, [&](const BodyRecord& record) {
        return world.IsAlive(record.Entity) && world.GetEntityPartition(record.Entity) == partition;
    });
    state.Commands.Flush();
    LastStructuralVersion = synced ? world.StructuralVersion(state.ActivePartitions) : kReconcileDue;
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
    LetGoWhere(world, state, [](const BodyRecord&) { return true; });
    state.Commands.Flush();
    state.ActivePartitions.Clear();
    LastStructuralVersion = world.StructuralVersion(state.ActivePartitions);
}
