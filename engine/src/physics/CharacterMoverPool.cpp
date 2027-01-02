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
#include <math/geometry/3d/CapsuleReach.h>
#include <physics/BodyInOpening.h>
#include <physics/CharacterMover.h>
#include <physics/CollisionProfiles.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <movement/components/MotionChannels.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <world/GravityFrame.h>
#include <world/SimulationTimeline.h>
#include <world/WorldGravity.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

namespace
{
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
    const auto extentAlong = [&](const Vec3d& axis) {
        return CapsuleReachAlong(axis, radius, CapsuleHalfSegment(shape), up);
    };
    const Vec3d half(extentAlong(Vec3d(1.0f, 0.0f, 0.0f)), extentAlong(Vec3d(0.0f, 1.0f, 0.0f)),
                     extentAlong(Vec3d(0.0f, 0.0f, 1.0f)));
    const Aabb3d swept = Aabb3d::FromCenterHalfExtent(centre, half)
                             .ExpandedToInclude(Aabb3d::FromCenterHalfExtent(centre + travel, half));
    const CharacterProbe probe = CharacterProbeOf(shape);
    const float beside = probe.Beside;
    Aabb3d probed(swept.Min - Vec3d(beside, beside, beside), swept.Max + Vec3d(beside, beside, beside));
    for (const Vec3d& reach : { up * probe.Above, up * -probe.Below })
        probed = probed.ExpandedToInclude(Aabb3d(swept.Min + reach, swept.Max + reach));
    return LocalCollisionMotion{ .Centre = centre, .Swept = swept, .Probed = probed, .Up = up };
}

// Whether the only thing holding a character up is the edge of a floor opening it fits through,
// which is no support once its centre is over the opening.
bool HeldUpByRim(const ApertureFrame& opening, const CharacterController& shape, const CharacterMoveResult& moved)
{
    const float fit = shape.Radius + std::max(0.0f, shape.SkinWidth) + ApertureTolerance::CapsuleFit;
    if (moved.Support.Kind == CharacterSupportKind::None || moved.Support.OnCarriedGeometry
        || std::min(opening.HalfExtents.X, opening.HalfExtents.Y) <= fit
        || !InsideApertureRectangle(opening, ApertureCoordinates(opening, moved.Position)))
        return false;
    // How near the opening's edge a contact is still on it.
    constexpr float edgeBand = 2.0f * ApertureTolerance::CollisionCut;
    const Vec3d& contact = moved.Support.ContactPoint;
    return ApertureSignedDistance(opening, contact) <= edgeBand
        && !InsideApertureRectangle(opening, ApertureCoordinates(opening, contact), -edgeBand);
}
} // namespace

struct CharacterMoverPool::State
{
    explicit State(World& world)
        : Commands(world)
        , PendingQuery(world)
        , ChangedControllers(world)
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
    Query<Read<CharacterController>, Read<CharacterMoverLink>, Changed<CharacterController>> ChangedControllers;
    uint32_t LastFrame = 0;
    // The motor consumes the composed request and publishes the facts the
    // movement pipeline reads next tick.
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
        Without<ActorTimeDilated>,
        Without<CharacterMoverSuspended>>;
    std::optional<CharacterDriveQuery> DriveQuery;
    StoragePartitionSet ActivePartitions;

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

    // Gives back the mover of every owner `leaves` names; a living one loses its link at the next flush.
    template <typename Leaves>
    void ReleaseWhere(const World& world, const Leaves& leaves)
    {
        for (uint32_t slot = 0; slot < Slots.size(); ++slot)
        {
            const EntityId owner = Slots[slot].Owner;
            if (!Slots[slot].Mover || !leaves(owner))
                continue;
            if (world.IsAlive(owner) && world.HasComponent<CharacterMoverLink>(owner))
                Commands.RemoveComponent<CharacterMoverLink>(owner);
            Slots[slot].Mover.reset();
            Slots[slot].Owner = EntityId{};
            Free.push_back(slot);
        }
    }

    // The slot holding the entity's mover; none when it has no mover here.
    [[nodiscard]] std::optional<uint32_t> SlotOf(const World& world, EntityId entity) const
    {
        const CharacterMoverLink* link = world.TryGet<CharacterMoverLink>(entity);
        if (link == nullptr || link->MoverSlot >= Slots.size())
            return std::nullopt;
        const Slot& slot = Slots[link->MoverSlot];
        return slot.Owner == entity && slot.Mover ? std::optional(link->MoverSlot) : std::nullopt;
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
        && world.IsRegistered<CharacterMoverSuspended>()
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

CollisionFilter CharacterCollision(const World& world, const CharacterController& controller)
{
    return CollisionProfilesOf(world).FilterOr(controller.Profile, kCharacterCollision);
}

void CharacterMoverPool::ApplyChangedProfiles(const World& world, const StoragePartitionSet& partitions)
{
    // What was written in the frame of the last look may have been written after it.
    const uint32_t reference = S->LastFrame > 0 ? S->LastFrame - 1 : 0;
    S->ChangedControllers.ForEachChunkIn(
        partitions,
        [&](auto& view) {
            const auto controllers = view.template Read<CharacterController>();
            const auto links = view.template Read<CharacterMoverLink>();
            for (uint32_t row = 0; row < view.Count(); ++row)
            {
                State::Slot& slot = S->Slots[links[row].MoverSlot];
                const CharacterController& controller = controllers[row];
                if (slot.Owner != view.Entity(row) || !slot.Mover || slot.Shape.Profile == controller.Profile)
                    continue;
                slot.Shape.Profile = controller.Profile;
                Simulation->SetCollisionFilter(slot.Mover->Body(), CharacterCollision(world, controller));
            }
        },
        reference);
    S->LastFrame = world.CurrentFrame();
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
    ApplyChangedProfiles(world, partitions);
    if (world.StructuralVersion(partitions) == LastStructuralVersion
        && state.ActivePartitions == partitions)
    {
        return;
    }

    ++ReconcileCount;
    const World& readOnly = world;

    // Characters bound now that had a parent, with where they stand.
    struct Detached
    {
        EntityId Entity;
        Transform3f Pose;
    };
    std::vector<Detached> detached;

    state.PendingQuery.ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto controllers = view.template Read<CharacterController>();
        for (uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId entity = view.Entity(index);
            const Transform3f pose = ComposeWorldTransform(readOnly, entity);
            // The motor moves a character in world space and writes its local
            // transform as such, so a character is a root: one placed under
            // another entity leaves it here, where it stands.
            if (readOnly.TryGetIfRegistered<Parent>(entity) != nullptr)
                detached.push_back({ entity, Transform3f{ pose.Position, pose.Rotation, Vec3d::One() } });
            const uint32_t slot = state.Allocate(entity);
            CharacterMoverConfig config;
            config.Radius = controllers[index].Radius;
            config.Height = controllers[index].Height;
            config.SlopeLimitDegrees = controllers[index].SlopeLimitDegrees;
            config.StepHeight = controllers[index].StepHeight;
            config.GroundSnapDistance = controllers[index].GroundSnapDistance;
            config.SkinWidth = controllers[index].SkinWidth;
            config.Mass = controllers[index].Mass;
            config.PushStrength = controllers[index].PushStrength;
            config.Up = UpOf(readOnly, entity);
            config.Owner = entity;
            config.Collision = CharacterCollision(readOnly, controllers[index]);
            state.Slots[slot].Shape = controllers[index];
            state.Slots[slot].Mover.emplace(*Simulation, config, pose.Position);
            state.Commands.AddComponent<CharacterMoverLink>(
                entity,
                CharacterMoverLink{ slot });
        }
    });

    state.ReleaseWhere(world, [&](EntityId owner) {
        return !world.IsAlive(owner) || !world.HasComponent<CharacterController>(owner)
            || !partitions.Contains(world.GetEntityPartition(owner));
    });

    for (const Detached& character : detached)
        state.Commands.RemoveComponent<Parent>(character.Entity);
    state.Commands.Flush();
    for (const Detached& character : detached)
    {
        if (LocalTransform* local = world.TryGet<LocalTransform>(character.Entity))
            local->Value = character.Pose;
        RequestTransformHistorySnap(world, character.Entity);
    }
    state.ActivePartitions = partitions;
    LastStructuralVersion = world.StructuralVersion(partitions);
}

LocalCollisionChoice CharacterMoverPool::ChooseStaticCollision(const World& world, EntityId entity, uint32_t slot,
                                                               const MotionRequest& request, const Vec3d& up,
                                                               float dt)
{
    if (Sets == nullptr || Sets->BuiltLinks() == 0)
        return {};
    const State::Slot& held = S->Slots[slot];
    std::optional<LocalCollisionKey> crossing;
    std::optional<LocalCollisionKey> leaving;
    if (const LinkCrossing* state = world.TryGetIfRegistered<LinkCrossing>(entity);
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
        Sets->Choose(crossing, MotionOf(held.Shape, held.Mover->GetPosition(), request.Velocity * dt, up),
                     std::cref(closed));
    if (choice.BeyondReach)
    {
        Sets->CountBeyondReach();
        Sets->AskReach(choice.At->Link, CharacterApertureReach(held.Shape, request.SpeedLimit * dt));
    }
    return choice;
}

namespace
{
// `request` is in the character's own time and its ground moves in the world's.
float ClosingSpeed(const MotionRequest& request, const SupportState& support, float timeScale)
{
    const Vec3d ground = timeScale > 0.0f ? support.SurfaceVelocity / timeScale : Vec3d::Zero();
    return (ground - request.Velocity).Dot(support.Normal);
}
} // namespace

CharacterSweep CharacterMoverPool::Sweep(
    const World& world,
    EntityId entity,
    uint32_t slot,
    const MotionRequest& request,
    CharacterTime time,
    float gravityStrength,
    KinematicState& kinematics,
    SupportState& support,
    LocalTransform& transform)
{
    CharacterMover& mover = *S->Slots[slot].Mover;
    const Vec3d up = request.UpAxis != Vec3d::Zero() ? request.UpAxis : UpOf(world, entity);
    const Gravity gravity{ .Up = up, .Strength = gravityStrength };
    CharacterMoveRequest move(gravity.Acceleration(), gravity.Up);
    move.Velocity = request.Velocity;
    move.GravityScale = request.GravityScale;
    move.DeltaSeconds = time.Seconds;
    move.TimeScale = time.Scale;
    const LocalCollisionChoice met = ChooseStaticCollision(world, entity, slot, request, up, time.Seconds);
    move.StaticCollision = met.Source;
    // The far lip of an opening, or its rim, would catch what is falling into it.
    move.AllowGroundSnap = request.AllowGroundSnap && met.FloorOpening == nullptr;
    move.AllowStairStep = met.FloorOpening == nullptr;

    const Vec3d from = mover.GetPosition();
    CharacterMoveResult result = mover.Move(move);
    mover.StandAtOpening(ApertureAt(world, slot));
    if (met.FloorOpening != nullptr && HeldUpByRim(*met.FloorOpening, S->Slots[slot].Shape, result))
        result.Support = {};

    // The achieved velocity is what locomotion reads next tick, so a character
    // that hit a wall does not keep the velocity it asked for.
    kinematics.Velocity = result.Velocity;
    const bool stood = support.Kind == SupportKind::Stable;
    support.Kind = ToSupportKind(result.Support.Kind);
    support.Surface = result.Support.Surface;
    support.SurfaceKind = result.Support.SurfaceKind;
    support.SurfaceFriction = result.Support.SurfaceFriction;
    support.ContactPoint = result.Support.ContactPoint;
    support.Normal = result.Support.Normal;
    support.SurfaceVelocity = result.Support.Velocity;
    if (support.Kind != SupportKind::Stable)
        support.ArrivalSpeed = 0.0f;
    else if (!stood)
        support.ArrivalSpeed = ClosingSpeed(request, support, time.Scale);

    transform.Value.Position = result.Position;
    // The mover's shape turns only with its up, so a turn about that is the
    // transform's alone.
    if (request.TurnRadians != 0.0f)
        transform.Value.Rotation =
            (Quat<float>::FromAxisAngle(up, request.TurnRadians) * transform.Value.Rotation).Normalized();
    return CharacterSweep{ .From = from, .To = result.Position };
}

void CharacterMoverPool::Watch(std::vector<KeyedAperture> apertures)
{
    Apertures = std::move(apertures);
}

const KeyedAperture* CharacterMoverPool::ApertureAt(const World& world, uint32_t slot) const
{
    if (Apertures.empty())
        return nullptr;
    const State::Slot& held = S->Slots[slot];
    const Vec3d centre = held.Mover->GetPosition();
    const Aabb3d bounds = MotionOf(held.Shape, centre, Vec3d::Zero(), UpOf(world, held.Owner)).Swept;
    const KeyedAperture* nearest = nullptr;
    float least = 0.0f;
    for (const KeyedAperture& aperture : Apertures)
    {
        const float ahead = ApertureSignedDistance(aperture.Frame, centre);
        if (ahead < -ApertureTolerance::PlaneSide || !MayBeMetThrough(aperture.Frame, bounds)
            || (nearest != nullptr && ahead >= least))
            continue;
        nearest = &aperture;
        least = ahead;
    }
    return nearest;
}

void CharacterMoverPool::SettleBeforeMoves(World& world)
{
    const World& reader = world;
    for (uint32_t index = 0; index < S->Slots.size(); ++index)
    {
        State::Slot& slot = S->Slots[index];
        if (!slot.Mover)
            continue;
        const bool sits = reader.HasComponent<CharacterMoverSuspended>(slot.Owner);
        slot.Mover->SetAside(sits);
        const LocalTransform* placed = reader.TryGet<LocalTransform>(slot.Owner);
        if (!sits && placed != nullptr && !IsSimulatedHere(reader, slot.Owner))
            (void)RestorePosition(world, slot.Owner, placed->Value.Position);
        slot.Mover->StandAtOpening(ApertureAt(reader, index));
    }
}

void CharacterMoverPool::Drive(
    World& world,
    const StoragePartitionSet& partitions,
    float dt)
{
    if (!ReadyToDrive(world) || !S)
        return;

    SettleBeforeMoves(world);
    State& state = *S;
    if (!state.DriveQuery)
        state.DriveQuery.emplace(world);
    const float gravityStrength = WorldGravityOf(world).Strength;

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
            if (!IsSimulatedHere(world, entity))
                continue;
            CharacterSweep swept = Sweep(world, entity, links[index].MoverSlot, requests[index], { .Seconds = dt },
                                         gravityStrength, kinematics[index], supports[index], transforms[index]);
            if (RecordingSweeps)
            {
                swept.Entity = entity;
                Sweeps.push_back(swept);
            }
        }
    });
}

PhysicsBodyId CharacterMoverPool::BodyOf(const World& world, EntityId entity) const
{
    if (!Ready(world) || !S)
        return {};
    const std::optional<uint32_t> slot = S->SlotOf(world, entity);
    return slot ? S->Slots[*slot].Mover->Body() : PhysicsBodyId{};
}

bool CharacterMoverPool::Step(World& world, EntityId entity,
                              const MotionRequest& request, CharacterTime time,
                              CharacterSweep* swept)
{
    if (!Ready(world) || !S)
        return false;

    const std::optional<uint32_t> slot = S->SlotOf(world, entity);
    if (!slot || std::as_const(world).HasComponent<CharacterMoverSuspended>(entity))
        return false;

    KinematicState* kinematics = world.TryGet<KinematicState>(entity);
    SupportState* support = world.TryGet<SupportState>(entity);
    LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    if (kinematics == nullptr || support == nullptr || transform == nullptr)
        return false;

    CharacterSweep result =
        Sweep(world, entity, *slot, request, time, WorldGravityOf(world).Strength, *kinematics, *support, *transform);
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
    const std::optional<uint32_t> slot = S->SlotOf(world, entity);
    LocalTransform* transform = world.TryGet<LocalTransform>(entity);
    if (!slot || transform == nullptr)
        return false;

    // No history snap: the pawn is being returned to where the authority says
    // it already was, and the replay that follows moves it on from there.
    CharacterMover& mover = *S->Slots[*slot].Mover;
    mover.StandAlong(UpOf(world, entity));
    mover.SetPosition(position);
    transform->Value.Position = position;
    return true;
}

void CharacterMoverPool::FindContacts(const World& world, EntityId entity)
{
    const std::optional<uint32_t> slot = Ready(world) && S ? S->SlotOf(world, entity) : std::nullopt;
    const KinematicState* motion = world.TryGet<KinematicState>(entity);
    const SupportState* support = world.TryGet<SupportState>(entity);
    if (slot && motion != nullptr && support != nullptr)
        S->Slots[*slot].Mover->FindContacts(motion->Velocity, support->Kind == SupportKind::Stable,
                                            StaticCollisionOf(world, entity, Vec3d::Zero()));
}

StaticCollisionSource CharacterMoverPool::StaticCollisionOf(const World& world, EntityId entity, const Vec3d& travel)
{
    const std::optional<uint32_t> slot = Ready(world) && S ? S->SlotOf(world, entity) : std::nullopt;
    if (!slot)
        return {};
    MotionRequest request;
    request.Velocity = travel;
    request.SpeedLimit = travel.Magnitude();
    return ChooseStaticCollision(world, entity, *slot, request, UpOf(world, entity), 1.0f).Source;
}

void CharacterMoverPool::SetHeight(const World& world, EntityId entity, float height)
{
    const std::optional<uint32_t> slot = Ready(world) && S ? S->SlotOf(world, entity) : std::nullopt;
    if (!slot)
        return;
    State::Slot& held = S->Slots[*slot];
    held.Shape.Height = height;
    held.Mover->SetCapsule(held.Shape.Radius, CapsuleHalfSegment(held.Shape));
}

void CharacterMoverPool::EvictPartition(
    World& world,
    StoragePartitionId partition)
{
    if (!Ready(world) || !S)
        return;

    State& state = *S;
    state.ReleaseWhere(world, [&](EntityId owner) {
        return world.IsAlive(owner) && world.GetEntityPartition(owner) == partition;
    });
    state.Commands.Flush();
    state.ActivePartitions.Remove(partition);
    LastStructuralVersion = world.StructuralVersion(state.ActivePartitions);
}

void CharacterMoverPool::EvictAll(World& world)
{
    if (!Ready(world) || !S)
        return;

    State& state = *S;
    state.ReleaseWhere(world, [](EntityId) { return true; });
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
