#include <physics/CharacterMoverPool.h>

#include <algorithm>
#include <optional>
#include <vector>

#include <ecs/CommandBuffer.h>
#include <ecs/Query.h>
#include <time/ActorTime.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CharacterMover.h>
#include <physics/CollisionProfiles.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <movement/components/MotionChannels.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverLink.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

namespace
{
Vec3d ReadPosition(const World& world, EntityId entity)
{
    if (const LocalTransform* transform =
            world.TryGet<LocalTransform>(entity))
    {
        return transform->Value.Position;
    }
    return Vec3d::Zero();
}

// The entity's pose in world space, from its own local transform and its
// parents', so a character bound under a placed instance keeps where it stands.
Transform3f ComposedPose(const World& world, EntityId entity)
{
    const LocalTransform* local = world.TryGet<LocalTransform>(entity);
    Transform3f pose = local != nullptr ? local->Value : Transform3f::Identity();
    for (const Parent* parent = world.TryGet<Parent>(entity); parent != nullptr && world.IsAlive(parent->Entity);
         parent = world.TryGet<Parent>(parent->Entity))
    {
        if (const LocalTransform* above = world.TryGet<LocalTransform>(parent->Entity))
            pose = above->Value * pose;
    }
    return pose;
}

// The motor's support classification and the movement component's are the same
// three cases named in each layer's own vocabulary; neither depends on the
// other's header.
SupportKind ToSupportKind(CharacterSupportKind kind)
{
    switch (kind)
    {
    case CharacterSupportKind::Stable: return SupportKind::Stable;
    case CharacterSupportKind::Steep:  return SupportKind::Steep;
    case CharacterSupportKind::None:   break;
    }
    return SupportKind::None;
}
// Metres past its capsule the mover's update reads: step-up, floor-stick, skin and contact scan.
float ProbeReachOf(const CharacterController& shape)
{
    return std::max(0.0f, shape.StepHeight) + std::max(0.0f, shape.GroundSnapDistance)
        + std::max(0.0f, shape.SkinWidth) + CharacterMover::ContactScanDistance;
}
} // namespace

struct CharacterMoverPool::State
{
    explicit State(World& world)
        : Commands(world)
        , PendingQuery(world)
    {
    }

    struct Slot
    {
        EntityId Owner;
        std::optional<CharacterMover> Mover;
        Vec3d CapsuleHalfExtents = Vec3d::Zero();
        float ProbeReach = 0.0f;
    };

    std::vector<Slot> Slots;
    std::vector<uint32_t> Free;
    CommandBuffer Commands;
    // Controllers still awaiting a mover. Without<CharacterMoverLink> is the
    // archetype-level form of the per-entity presence test, so an already-bound
    // controller costs nothing to skip.
    Query<Read<CharacterController>, Without<CharacterMoverLink>> PendingQuery;
    // The motor consumes the composed request and publishes the facts the
    // movement pipeline reads next tick; the authored controller shape is only
    // needed when a mover is created.
    //
    // Built on the first drive, not with the pool: naming a component the
    // world never registered is an assert, and a physics-only world binds
    // movers without ever driving them.
    using CharacterDriveQuery = Query<
        Write<LocalTransform>,
        Read<CharacterMoverLink>,
        Write<MotionRequest>,
        Write<KinematicState>,
        Write<SupportState>,
        Without<ActorTimeDilated>>;
    std::optional<CharacterDriveQuery> DriveQuery;
    StoragePartitionSet ActivePartitions;

    // Characters bound this reconcile that had a parent, with where they stand.
    struct Detach
    {
        EntityId Entity;
        Transform3f Pose;
    };
    std::vector<Detach> Unparented;

    uint32_t Allocate(EntityId owner)
    {
        if (!Free.empty())
        {
            const uint32_t slot = Free.back();
            Free.pop_back();
            Slots[slot].Owner = owner;
            return slot;
        }

        Slots.push_back(Slot{ owner, std::nullopt });
        return static_cast<uint32_t>(Slots.size() - 1);
    }

    void Release(uint32_t slot)
    {
        Slots[slot].Mover.reset();
        Slots[slot].Owner = EntityId{};
        Free.push_back(slot);
    }
};

CharacterMoverPool::CharacterMoverPool(PhysicsWorld& world, LocalCollisionSets* localCollision)
    : Simulation(&world)
    , Sets(localCollision)
{
}

CharacterMoverPool::~CharacterMoverPool() = default;

size_t CharacterMoverPool::MoverCount() const
{
    return S ? S->Slots.size() - S->Free.size() : 0;
}

void CharacterMoverPool::ObserveSensors(SensorOverlaps& observations)
{
    if (S)
        for (auto& slot : S->Slots)
            if (slot.Mover)
                slot.Mover->ObserveSensors(slot.Owner, observations);
}

bool CharacterMoverPool::Ready(const World& world) const
{
    return world.IsRegistered<CharacterController>()
        && world.IsRegistered<CharacterMoverLink>()
        && world.IsRegistered<LocalTransform>();
}

bool CharacterMoverPool::ReadyToDrive(const World& world) const
{
    // Binding a mover needs only the authored capsule; driving one needs the
    // movement components it reads and writes. A world that has characters but
    // no movement pipeline still binds them, which is what the residency tests
    // and a physics-only host rely on.
    return Ready(world)
        && world.IsRegistered<MotionRequest>()
        && world.IsRegistered<KinematicState>()
        && world.IsRegistered<SupportState>()
        && world.IsRegistered<ActorTimeDilated>();
}

CharacterMoverPool::State& CharacterMoverPool::EnsureState(World& world)
{
    if (!S)
        S = std::make_unique<State>(world);
    return *S;
}

void CharacterMoverPool::Reconcile(
    World& world,
    const StoragePartitionSet& partitions)
{
    if (!Ready(world))
        return;

    // Movers exist only for controllers in the active set, so only that set's
    // structural churn can change what needs a mover.
    State& state = EnsureState(world);
    if (world.StructuralVersion(partitions) == LastStructuralVersion
        && state.ActivePartitions == partitions)
    {
        return;
    }

    ++ReconcileCount;
    const World& readOnly = world;
    const CollisionProfiles& profiles = CollisionProfilesOf(readOnly);

    state.PendingQuery.ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto controllers = view.template Read<CharacterController>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId entity = view.Entity(index);
            // The motor moves a character in world space and writes its local
            // transform as such, so a character is a root: one placed under
            // another entity leaves it here, where it stands.
            if (world.IsRegistered<Parent>() && readOnly.TryGet<Parent>(entity) != nullptr)
            {
                Transform3f pose = ComposedPose(readOnly, entity);
                pose.Scale = Vec3d::One();
                state.Unparented.push_back({ entity, pose });
            }
            const uint32_t slot = state.Allocate(entity);
            CharacterMoverConfig config;
            config.Radius = controllers[index].Radius;
            config.Height = controllers[index].Height;
            config.SlopeLimitDegrees = controllers[index].SlopeLimitDegrees;
            config.StepHeight = controllers[index].StepHeight;
            config.GroundSnapDistance = controllers[index].GroundSnapDistance;
            config.SkinWidth = controllers[index].SkinWidth;
            config.Owner = entity;
            config.Collision = profiles.FilterOr(controllers[index].Profile, kCharacterCollision);
            const float radius = controllers[index].Radius;
            state.Slots[slot].CapsuleHalfExtents =
                Vec3d(radius, radius + CapsuleHalfSegment(controllers[index]), radius);
            state.Slots[slot].ProbeReach = ProbeReachOf(controllers[index]);
            state.Slots[slot].Mover.emplace(
                *Simulation,
                config,
                state.Unparented.empty() || state.Unparented.back().Entity != entity
                    ? ReadPosition(readOnly, entity)
                    : state.Unparented.back().Pose.Position);
            state.Commands.AddComponent<CharacterMoverLink>(
                entity,
                CharacterMoverLink{ slot });
        }
    });

    for (uint32_t slot = 0; slot < state.Slots.size(); ++slot)
    {
        if (!state.Slots[slot].Mover)
            continue;

        const EntityId owner = state.Slots[slot].Owner;
        const bool alive = world.IsAlive(owner);
        const bool hasController = alive
            && world.HasComponent<CharacterController>(owner);
        const bool active = alive
            && partitions.Contains(world.GetEntityPartition(owner));
        if (alive && hasController && active)
            continue;

        if (alive && world.HasComponent<CharacterMoverLink>(owner))
            state.Commands.RemoveComponent<CharacterMoverLink>(owner);
        state.Release(slot);
    }

    for (const State::Detach& detach : state.Unparented)
        state.Commands.RemoveComponent<Parent>(detach.Entity);
    state.Commands.Flush();
    for (const State::Detach& detach : state.Unparented)
    {
        if (LocalTransform* local = world.TryGet<LocalTransform>(detach.Entity))
            local->Value = detach.Pose;
        RequestTransformHistorySnap(world, detach.Entity);
    }
    state.Unparented.clear();
    state.ActivePartitions = partitions;
    LastStructuralVersion = world.StructuralVersion(partitions);
}

StaticCollisionSource CharacterMoverPool::ChooseStaticCollision(const World& world, EntityId entity, uint32_t slot,
                                                                const MotionRequest& request, float dt)
{
    if (Sets == nullptr || Sets->BuiltLinks() == 0)
        return {};
    const State::Slot& held = S->Slots[slot];
    std::optional<LocalCollisionKey> crossing;
    if (const LinkCrossing* state = world.IsRegistered<LinkCrossing>() ? world.TryGet<LinkCrossing>(entity) : nullptr;
        state != nullptr && state->Phase != CrossingPhase::Clear)
        crossing = LocalCollisionKey{ state->Link, CrossingApertureSide(*state) };
    const Vec3d centre = held.Mover->GetPosition();
    const float hysteresis = ApertureTolerance::ClearHysteresis;
    const Vec3d half = held.CapsuleHalfExtents + Vec3d(hysteresis, hysteresis, hysteresis);
    const Aabb3d swept = Aabb3d::FromCenterHalfExtent(centre, half)
                             .ExpandedToInclude(Aabb3d::FromCenterHalfExtent(centre + request.Velocity * dt, half));
    const Vec3d probe(held.ProbeReach, held.ProbeReach, held.ProbeReach);
    const LocalCollisionChoice choice =
        Sets->Choose(crossing, LocalCollisionMotion{ .Centre = centre,
                                                     .Swept = swept,
                                                     .Probed = Aabb3d(swept.Min - probe, swept.Max + probe) });
    if (choice.BeyondReach)
        Sets->CountBeyondReach();
    return choice.Source;
}

CharacterSweep CharacterMoverPool::Sweep(
    const World& world,
    EntityId entity,
    uint32_t slot,
    const MotionRequest& request,
    float dt,
    const Vec3d& gravity,
    KinematicState& kinematics,
    SupportState& support,
    LocalTransform& transform)
{
    CharacterMover& mover = *S->Slots[slot].Mover;
    CharacterMoveRequest move(gravity, request.UpAxis);
    move.Velocity = request.Velocity;
    move.GravityScale = request.GravityScale;
    move.DeltaSeconds = dt;
    move.StaticCollision = ChooseStaticCollision(world, entity, slot, request, dt);

    const Vec3d from = mover.GetPosition();
    const CharacterMoveResult result = mover.Move(move);

    // The achieved velocity is what locomotion reads next tick, so a character
    // that hit a wall does not keep the velocity it asked for.
    kinematics.Velocity = result.Velocity;
    support.Kind = ToSupportKind(result.Support.Kind);
    support.Surface = result.Support.Surface;
    support.ContactPoint = result.Support.ContactPoint;
    support.Normal = result.Support.Normal;
    support.SurfaceVelocity = result.Support.Velocity;

    transform.Value.Position = result.Position;
    // The mover's shape is upright and turns with nothing, so a turn is the
    // transform's alone.
    if (request.TurnRadians != 0.0f)
        transform.Value.Rotation =
            (Quat<float>::FromAxisAngle(request.UpAxis, request.TurnRadians) * transform.Value.Rotation).Normalized();
    return CharacterSweep{ .From = from, .To = result.Position };
}

void CharacterMoverPool::Drive(
    World& world,
    const StoragePartitionSet& partitions,
    float dt)
{
    if (!ReadyToDrive(world) || !S)
        return;

    State& state = *S;
    if (!state.DriveQuery)
        state.DriveQuery.emplace(world);
    const Vec3d gravity = GravityOf(world).Acceleration();

    state.DriveQuery->ForEachChunkIn(partitions, [&](auto& view)
    {
        auto transforms = view.template Write<LocalTransform>();
        const auto links = view.template Read<CharacterMoverLink>();
        auto requests = view.template Write<MotionRequest>();
        auto kinematics = view.template Write<KinematicState>();
        auto supports = view.template Write<SupportState>();

        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId entity = view.Entity(index);
            CharacterSweep swept = Sweep(world, entity, links[index].MoverSlot, requests[index], dt, gravity,
                                         kinematics[index], supports[index], transforms[index]);
            if (RecordingSweeps)
            {
                swept.Entity = entity;
                Sweeps.push_back(swept);
            }
        }
    });
}

bool CharacterMoverPool::Step(World& world, EntityId entity,
                              const MotionRequest& request, float dt,
                              CharacterSweep* swept)
{
    if (!Ready(world) || !S)
        return false;

    const CharacterMoverLink* link = world.TryGet<CharacterMoverLink>(entity);
    if (link == nullptr || link->MoverSlot >= S->Slots.size())
        return false;
    State::Slot& slot = S->Slots[link->MoverSlot];
    if (slot.Owner != entity || !slot.Mover)
        return false;

    KinematicState* kinematics = world.TryGet<KinematicState>(entity);
    SupportState* support = world.TryGet<SupportState>(entity);
    LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    if (kinematics == nullptr || support == nullptr || transform == nullptr)
        return false;

    CharacterSweep result =
        Sweep(world, entity, link->MoverSlot, request, dt, GravityOf(world).Acceleration(), *kinematics, *support,
              *transform);
    if (swept != nullptr)
    {
        result.Entity = entity;
        *swept = result;
    }
    return true;
}

bool CharacterMoverPool::RestorePosition(World& world, EntityId entity,
                                         const Vec3d& position)
{
    if (!Ready(world) || !S)
        return false;
    const CharacterMoverLink* link = world.TryGet<CharacterMoverLink>(entity);
    LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    if (link == nullptr || transform == nullptr || link->MoverSlot >= S->Slots.size())
        return false;
    State::Slot& slot = S->Slots[link->MoverSlot];
    if (slot.Owner != entity || !slot.Mover)
        return false;

    // No history snap: the pawn is being returned to where the authority says
    // it already was, and the replay that follows moves it on from there.
    slot.Mover->SetPosition(position);
    transform->Value.Position = position;
    return true;
}

void CharacterMoverPool::EvictPartition(
    World& world,
    StoragePartitionId partition)
{
    if (!Ready(world) || !S)
        return;

    State& state = *S;
    for (uint32_t slot = 0; slot < state.Slots.size(); ++slot)
    {
        if (!state.Slots[slot].Mover)
            continue;

        const EntityId owner = state.Slots[slot].Owner;
        if (!world.IsAlive(owner)
            || world.GetEntityPartition(owner) != partition)
        {
            continue;
        }

        if (world.HasComponent<CharacterMoverLink>(owner))
            state.Commands.RemoveComponent<CharacterMoverLink>(owner);
        state.Release(slot);
    }
    state.Commands.Flush();
    state.ActivePartitions.Remove(partition);
    LastStructuralVersion = world.StructuralVersion(state.ActivePartitions);
}

void CharacterMoverPool::EvictAll(World& world)
{
    if (!Ready(world) || !S)
        return;

    State& state = *S;
    for (uint32_t slot = 0; slot < state.Slots.size(); ++slot)
    {
        if (!state.Slots[slot].Mover)
            continue;

        const EntityId owner = state.Slots[slot].Owner;
        if (world.IsAlive(owner)
            && world.HasComponent<CharacterMoverLink>(owner))
        {
            state.Commands.RemoveComponent<CharacterMoverLink>(owner);
        }
        state.Release(slot);
    }
    state.Commands.Flush();
    state.ActivePartitions.Clear();
    LastStructuralVersion = world.StructuralVersion(state.ActivePartitions);
}

bool CharacterMoverPool::SetPosition(World& world, EntityId entity,
                                     const Vec3d& position)
{
    if (!RestorePosition(world, entity, position))
        return false;
    // This is a teleport, not motion. Rendering must not blend the character
    // across the gap it just skipped.
    RequestTransformHistorySnap(world, entity);
    return true;
}

void PlaceCharacterCentre(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& centre,
                          CharacterPlacement placement)
{
    const bool snapped = placement == CharacterPlacement::Snapped;
    const bool moved = movers != nullptr
        && (snapped ? movers->SetPosition(world, entity, centre) : movers->RestorePosition(world, entity, centre));
    if (!moved)
    {
        if (LocalTransform* transform = world.TryGet<LocalTransform>(entity))
            transform->Value.Position = centre;
        if (snapped)
            RequestTransformHistorySnap(world, entity);
    }
    if (WorldTransform* transform = world.TryGet<WorldTransform>(entity))
        transform->Value.Position = centre;
}
