#include <physics/CharacterMoverPool.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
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

// What one sweep of `shape` from `centre` along `travel` touches and reads.
LocalCollisionMotion MotionOf(const CharacterController& shape, const Vec3d& centre, const Vec3d& travel,
                              const Vec3d& up)
{
    const float radius = shape.Radius + ApertureTolerance::ClearHysteresis;
    const Vec3d half(radius, radius + CapsuleHalfSegment(shape), radius);
    const Aabb3d swept = Aabb3d::FromCenterHalfExtent(centre, half)
                             .ExpandedToInclude(Aabb3d::FromCenterHalfExtent(centre + travel, half));
    const CharacterProbe probe = CharacterProbeOf(shape);
    const float beside = probe.Beside;
    Aabb3d probed(swept.Min - Vec3d(beside, beside, beside), swept.Max + Vec3d(beside, beside, beside));
    for (const Vec3d& reach : { up * probe.Above, up * -probe.Below })
        probed = probed.ExpandedToInclude(Aabb3d(swept.Min + reach, swept.Max + reach));
    return LocalCollisionMotion{ .Centre = centre, .Swept = swept, .Probed = probed, .Up = up };
}

// Whether a character over an opening it fits through is held up by its rim, or the edges of the floor under it.
bool SlidesOffRim(const ApertureFrame& opening, const CharacterController& shape, const CharacterMoveResult& moved)
{
    const float fit = shape.Radius + std::max(0.0f, shape.SkinWidth) + ApertureTolerance::CapsuleFit;
    if (moved.Support.Kind == CharacterSupportKind::None || moved.Support.OnCarriedGeometry
        || std::min(opening.HalfExtents.X, opening.HalfExtents.Y) <= fit
        || !InsideApertureRectangle(opening, ApertureCoordinates(opening, moved.Position)))
        return false;
    constexpr float edge = 2.0f * ApertureTolerance::CollisionCut;
    const Vec3d& contact = moved.Support.ContactPoint;
    return ApertureSignedDistance(opening, contact) <= edge
        && !InsideApertureRectangle(opening, ApertureCoordinates(opening, contact), -edge);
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
        std::optional<CharacterMover> Mover{};
        CharacterController Shape{};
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

        Slots.push_back(Slot{ .Owner = owner });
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
            state.Slots[slot].Shape = controllers[index];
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

LocalCollisionChoice CharacterMoverPool::ChooseStaticCollision(const World& world, EntityId entity, uint32_t slot,
                                                               const MotionRequest& request, float dt)
{
    if (Sets == nullptr || Sets->BuiltLinks() == 0)
        return {};
    const State::Slot& held = S->Slots[slot];
    std::optional<LocalCollisionKey> crossing;
    std::optional<LocalCollisionKey> leaving;
    if (const LinkCrossing* state = world.IsRegistered<LinkCrossing>() ? world.TryGet<LinkCrossing>(entity) : nullptr;
        state != nullptr && state->Phase != CrossingPhase::Clear)
    {
        crossing = LocalCollisionKey{ state->Link, CrossingApertureSide(*state) };
        if (state->Phase == CrossingPhase::Committed)
            leaving = crossing;
    }
    // What has just come out of an end that lets nothing in still stands in its opening.
    const auto closed = [&](LocalCollisionKey at) {
        return ClosedTo != nullptr && at != leaving && ClosedTo(world, entity, at);
    };
    const LocalCollisionChoice choice =
        Sets->Choose(crossing, MotionOf(held.Shape, held.Mover->GetPosition(), request.Velocity * dt, request.UpAxis),
                     std::cref(closed));
    if (choice.BeyondReach)
    {
        Sets->CountBeyondReach();
        Sets->AskReach(choice.At->Link, CharacterApertureReach(held.Shape, request.SpeedLimit * dt));
    }
    return choice;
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
    const LocalCollisionChoice met = ChooseStaticCollision(world, entity, slot, request, dt);
    move.StaticCollision = met.Source;
    // The far lip of an opening, or its rim, would catch what is falling into it.
    move.AllowGroundSnap = met.FloorOpening == nullptr;
    move.AllowStairStep = met.FloorOpening == nullptr;

    const Vec3d from = mover.GetPosition();
    CharacterMoveResult result = mover.Move(move);
    if (met.FloorOpening != nullptr && SlidesOffRim(*met.FloorOpening, S->Slots[slot].Shape, result))
        result.Support = {};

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

CharacterMover* CharacterMoverPool::MoverOf(const World& world, EntityId entity) const
{
    if (!Ready(world) || !S)
        return nullptr;
    const CharacterMoverLink* link = world.TryGet<CharacterMoverLink>(entity);
    if (link == nullptr || link->MoverSlot >= S->Slots.size())
        return nullptr;
    State::Slot& slot = S->Slots[link->MoverSlot];
    return slot.Owner == entity && slot.Mover ? &*slot.Mover : nullptr;
}

PhysicsBodyId CharacterMoverPool::BodyOf(const World& world, EntityId entity) const
{
    const CharacterMover* mover = MoverOf(world, entity);
    return mover != nullptr ? mover->Body() : PhysicsBodyId{};
}

bool CharacterMoverPool::Step(World& world, EntityId entity,
                              const MotionRequest& request, float dt,
                              CharacterSweep* swept)
{
    if (MoverOf(world, entity) == nullptr)
        return false;

    KinematicState* kinematics = world.TryGet<KinematicState>(entity);
    SupportState* support = world.TryGet<SupportState>(entity);
    LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    if (kinematics == nullptr || support == nullptr || transform == nullptr)
        return false;

    CharacterSweep result =
        Sweep(world, entity, std::as_const(world).TryGet<CharacterMoverLink>(entity)->MoverSlot, request, dt,
              GravityOf(world).Acceleration(), *kinematics, *support, *transform);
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
    CharacterMover* const mover = MoverOf(world, entity);
    LocalTransform* transform = mover != nullptr ? world.TryGet<LocalTransform>(entity) : nullptr;
    if (transform == nullptr)
        return false;

    // No history snap: the pawn is being returned to where the authority says
    // it already was, and the replay that follows moves it on from there.
    mover->SetPosition(position);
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
