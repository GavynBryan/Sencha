#include <seat/SeatSystem.h>

#include <app/GameContexts.h>
#include <controller/LookOrientation.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputActionSource.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <physics/BodiesAtApertures.h>
#include <physics/CharacterMoverPool.h>
#include <physics/LinkPath.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/VehicleControls.h>
#include <seat/SeatDriving.h>
#include <seat/SeatRelations.h>
#include <seat/SeatsThroughLinks.h>
#include <time/ActorTimeSystem.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
// Radians about up that what faced `from` and now faces `to` has gone round, both measured in one gravity frame. By its
// heading, since the turns between ticks of what leans do not add up to where it heads.
float TurnedRound(const Quatf& from, const Quatf& to)
{
    constexpr float kSteep = 0.9f;
    const auto isSteep = [](const Quatf& facing) {
        return std::abs(facing.RotateVector(Vec3d::Forward()).Y) > kSteep;
    };
    // A nose that goes past straight up heads the other way at once, and nobody has turned round.
    if (isSteep(from) || isSteep(to))
        return YawOfRotation(to * from.Inverse());
    return std::remainder(YawOfRotation(to) - YawOfRotation(from), 2.0f * std::numbers::pi_v<float>);
}

// Turns a look measured in `before` into one in `after`, as though its owner were tipped the shortest way from the
// one up to the other.
Quatf TurnOfLookBetween(const GravityFrame& before, const GravityFrame& after)
{
    const Quatf tipped = ShortestTurnFromUp(WorldToFrame(before, UpOf(after)));
    return WorldToFrame(after, FrameToWorld(before, tipped));
}

const LocomotionModeEntry* SeatedModeOf(const World& world)
{
    const LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
    return modes != nullptr ? modes->Find(kSeatedMode) : nullptr;
}

bool IsInSeatedMode(const World& world, EntityId character)
{
    const LocomotionModeEntry* seated = SeatedModeOf(world);
    const CharacterMovement* movement = world.TryGetIfRegistered<CharacterMovement>(character);
    return seated != nullptr && movement != nullptr && movement->Mode == seated->Id;
}

void SitDown(World& world, EntityId character)
{
    const LocomotionModeEntry* seated = SeatedModeOf(world);
    if (seated == nullptr)
        return;
    // A save keeps the mode and not what the mode holds.
    if (IsInSeatedMode(world, character))
        seated->EnterSession(world, character);
    else
        (void)RequestLocomotionMode(world, character, seated->Id, ModeRequestClass::Forced);
}

// How often what carries the seat has been relocated.
std::uint32_t SeatSerialOf(const World& world, EntityId seat, EntityId host)
{
    return RelocationSerialOf(world, host.IsValid() ? host : seat);
}

bool IsNearer(const Vec3d& from, const Vec3d& place, const Vec3d& other)
{
    return (place - from).SqrMagnitude() < (other - from).SqrMagnitude();
}

void Publish(World& world, std::vector<SeatThroughLink> through)
{
    if (SeatsThroughLinks* seats = world.TryGetResource<SeatsThroughLinks>())
        seats->All = std::move(through);
    else if (!through.empty())
        world.AddResource<SeatsThroughLinks>().All = std::move(through);
}
} // namespace

void SeatSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<SeatOccupancy>() || !world.IsRegistered<CharacterMoverSuspended>())
        return;
    SettleClaims(world, ctx.Partitions);
    StandUpTheUnseated(world, ctx.Partitions);
    Drive(world);
}

void SeatSystem::SettleClaims(World& world, const StoragePartitionSet& partitions)
{
    const World& reader = world;
    Claims.clear();
    reader.ForEachComponent<SeatOccupancy>([&](EntityId occupant, const SeatOccupancy& sits) {
        if (partitions.Contains(reader.GetEntityPartition(occupant)))
            Claims.push_back({ occupant, SeatOf(reader, occupant), sits.Seat.Entity.IsValid() });
    });
    std::ranges::sort(Claims, {}, &Claim::Occupant);
    std::swap(Sittings, SatBefore);
    Sittings.clear();
    for (const Claim& claim : Claims)
    {
        const std::optional<Sitting> sitting = Settle(reader, claim);
        if (!sitting)
        {
            world.RemoveComponent<SeatOccupancy>(claim.Occupant);
            continue;
        }
        if (!reader.HasComponent<CharacterMoverSuspended>(claim.Occupant))
            SitDown(world, claim.Occupant);
        if (sitting->Seat.IsValid())
            Sittings.push_back(*sitting);
    }
}

std::optional<SeatSystem::Sitting> SeatSystem::Settle(const World& world, const Claim& claim) const
{
    const auto before = std::ranges::find(SatBefore, claim.Occupant, &Sitting::Occupant);
    const bool hasSat = before != SatBefore.end();
    // After a load the seat may come later, and is waited for; one that was here is gone.
    if (!claim.Seat.IsValid())
        return hasSat || claim.WasHere ? std::nullopt : std::optional(Sitting{ .Occupant = claim.Occupant });
    if (world.TryGetIfRegistered<Seat>(claim.Seat) == nullptr)
        return std::nullopt;
    if (std::ranges::find(Sittings, claim.Seat, &Sitting::Seat) != Sittings.end())
        return std::nullopt;
    const EntityId host = HostOf(world, claim.Seat);
    Sitting now{ .Occupant = claim.Occupant,
                 .Seat = claim.Seat,
                 .Host = host,
                 .OccupantSerial = RelocationSerialOf(world, claim.Occupant),
                 .SeatSerial = SeatSerialOf(world, claim.Seat, host),
                 .Last = ComposeWorldTransform(world, claim.Seat),
                 .SatDownInPlay = hasSat || !IsInSeatedMode(world, claim.Occupant) };
    if (!hasSat || before->Seat != claim.Seat)
        return now;
    // The vehicle went, or a teleport took one from the other. Going through a link in it does not.
    if (before->Host != now.Host || before->OccupantSerial != now.OccupantSerial || before->SeatSerial != now.SeatSerial)
        return std::nullopt;
    return *before;
}

void SeatSystem::StandUpTheUnseated(World& world, const StoragePartitionSet& partitions)
{
    if (!Unseated)
        Unseated.emplace(world);
    Standing.clear();
    Unseated->ForEachChunkIn(partitions, [&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Standing.push_back(view.Entity(row));
    });
    if (const LocomotionModeRegistry* modes = std::as_const(world).TryGetResource<LocomotionModeRegistry>())
        for (const EntityId character : Standing)
            (void)RequestLocomotionMode(world, character, modes->FreeMode(), ModeRequestClass::Forced);
}

void SeatSystem::Drive(World& world)
{
    const World& reader = world;
    std::swap(Driven, DrivenBefore);
    Driven.clear();
    const VehicleInputActions* actions = reader.TryGetResource<VehicleInputActions>();
    if (!Sittings.empty() && actions != nullptr && world.IsRegistered<VehicleControls>())
    {
        const InputActionSources sources(reader);
        for (const Sitting& sitting : Sittings)
        {
            const Seat* seat = reader.TryGet<Seat>(sitting.Seat);
            // One that no input steers drives by writing the controls itself.
            if (seat == nullptr || !seat->Drives || !reader.HasComponent<InputActionSourceRef>(sitting.Occupant)
                || IsActorStopped(reader, sitting.Occupant))
                continue;
            const EntityId vehicle = HostOf(reader, sitting.Seat);
            if (VehicleControls* controls = world.TryGet<VehicleControls>(vehicle))
            {
                *controls = VehicleControlsFrom(sources.TickFor(sitting.Occupant), *actions);
                Driven.push_back(vehicle);
            }
        }
    }
    for (const EntityId left : DrivenBefore)
        if (std::ranges::find(Driven, left) == Driven.end() && world.IsAlive(left))
            if (VehicleControls* controls = world.TryGet<VehicleControls>(left))
                *controls = { .Handbrake = 1.0f };
}

std::optional<LocalCollisionKey> SeatSystem::OpeningBefore(const World& world, const Sitting& sitting,
                                                           const Vec3d& seat) const
{
    const KeyedAperture* opening = AtApertures != nullptr ? AtApertures->OpeningOf(sitting.Host) : nullptr;
    const PhysicsBodyLink* body = world.TryGetIfRegistered<PhysicsBodyLink>(sitting.Host);
    if (opening == nullptr || body == nullptr)
        return std::nullopt;
    // One already past it stays so until the seat is back in front, whatever edge of the opening the car turns at.
    if (sitting.Through == opening->Key)
        return ApertureSignedDistance(opening->Frame, seat) < 0.0f ? sitting.Through : std::nullopt;
    const Vec3d middle = Movers->Physics().GetMassProperties(body->Body).CenterOfMass;
    return CrossApertureFromFront(opening->Frame, middle, seat, ApertureTolerance::CollisionCut)
        ? std::optional(opening->Key)
        : std::nullopt;
}

void SeatSystem::FollowThroughLinks(World& world)
{
    if (AtApertures == nullptr)
        return;
    std::vector<SeatThroughLink> through;
    for (Sitting& sitting : Sittings)
    {
        if (!std::as_const(world).HasComponent<SeatOccupancy>(sitting.Occupant) || !world.IsAlive(sitting.Seat))
            continue;
        const bool wasMoved = sitting.IsPlaced
            && RelocationSerialOf(std::as_const(world), sitting.Occupant) != sitting.OccupantSerial;
        if (wasMoved || !Follow(world, sitting))
            world.RemoveComponent<SeatOccupancy>(sitting.Occupant);
        else if (sitting.Through)
            through.push_back({ sitting.Occupant, *sitting.Through });
    }
    Publish(world, std::move(through));
}

bool SeatSystem::Follow(World& world, Sitting& sitting)
{
    const World& reader = world;
    const Transform3f seat = ComposeWorldTransform(reader, sitting.Seat);
    const std::optional<LocalCollisionKey> now = OpeningBefore(reader, sitting, seat.Position);
    const std::optional<LocalCollisionKey> hostCameOut = CameOutOf(sitting.Host);
    const std::uint32_t seatSerial = SeatSerialOf(reader, sitting.Seat, sitting.Host);
    const bool wasTeleported = seatSerial != sitting.SeatSerial + (hostCameOut ? 1u : 0u);
    if (wasTeleported)
        return false;
    if (!sitting.Through && !now && !hostCameOut)
        return true;
    const ResolvedLinks* links = reader.TryGetResource<ResolvedLinks>();
    const ResolvedLink* past = links != nullptr && now ? links->Find(now->Link) : nullptr;
    if (links == nullptr || (now && past == nullptr))
        return false;
    const Transform3f beyond = now ? MappingFrom(*past, now->Side) : Transform3f::Identity();
    const Transform3f seen = beyond * seat;
    // A vehicle that came out this tick was still on their side when they sat down.
    if (now && !hostCameOut)
        StartOnTheirSide(reader, sitting, *now, beyond, seat);

    if (!TakeToSeat(world, sitting, OtherEnd(hostCameOut), now, seen.Position))
        return false;
    sitting.SeatSerial = seatSerial;
    sitting.Through = now;
    return true;
}

bool SeatSystem::TakeToSeat(World& world, Sitting& sitting, const std::optional<LocalCollisionKey>& hostEntered,
                            const std::optional<LocalCollisionKey>& opening, const Vec3d& place)
{
    const std::optional<LocalCollisionKey> back = OtherEnd(sitting.Through);
    LinkPath path;
    if (!path.Append(back) || !path.Append(hostEntered) || !path.Append(opening))
        return false;
    return std::ranges::all_of(path.Hops(), [&](const LocalCollisionKey& entered) {
        return TakeThrough(world, sitting, entered, entered == back ? LinkWay::Back : LinkWay::In, place);
    });
}

void SeatSystem::StartOnTheirSide(const World& world, Sitting& sitting, const LocalCollisionKey& opening,
                                  const Transform3f& beyond, const Transform3f& seat)
{
    const Vec3d occupant = ComposeWorldTransform(world, sitting.Occupant).Position;
    if (sitting.IsPlaced || !IsNearer(occupant, (beyond * seat).Position, seat.Position))
        return;
    sitting.Through = opening;
    sitting.Last = beyond * sitting.Last;
}

std::optional<LocalCollisionKey> SeatSystem::CameOutOf(EntityId host) const
{
    const auto sweep = std::ranges::find(AtApertures->Sweeps(), host, &BodySweep::Entity);
    return sweep != AtApertures->Sweeps().end() ? sweep->CameOut : std::nullopt;
}

bool SeatSystem::TakeThrough(World& world, Sitting& sitting, const LocalCollisionKey& entered, LinkWay way,
                             const Vec3d& to)
{
    const World& reader = world;
    const ResolvedLink* link = reader.TryGetResource<ResolvedLinks>()->Find(entered.Link);
    if (link == nullptr)
        return false;
    const ResolvedLinkEnd entry = EndOf(*link, entered.Side);
    const ApertureFrame& exit = *EndOf(*link, OtherSide(entered.Side)).Frame;
    if (!CarryCharacterThroughLink(world, sitting.Occupant, entry, way,
                                   FractionAtLinkedPlanes(*entry.Frame, exit, sitting.Last.Position, to, 0.0f)))
        return false;
    sitting.Last = MappingFrom(*link, entered.Side) * sitting.Last;
    sitting.OccupantSerial = RelocationSerialOf(reader, sitting.Occupant);
    return true;
}

void SeatSystem::Physics(PhysicsContext& ctx)
{
    const World& world = ctx.Entities;
    if (!(ctx.Time.DeltaSeconds > 0.0))
        return;
    for (Sitting& sitting : Sittings)
    {
        const bool stillSits = world.HasComponent<SeatOccupancy>(sitting.Occupant) && world.IsAlive(sitting.Seat);
        // One whose seat was teleported this tick stays behind, and is on foot from the next.
        if (stillSits && SeatSerialOf(world, sitting.Seat, sitting.Host) == sitting.SeatSerial)
            Place(ctx.Entities, sitting, ctx.Time);
    }
}

GravityFrame SeatSystem::TakeVehiclesGravity(World& world, const Sitting& sitting, std::uint64_t tick)
{
    const World& reader = world;
    const EntityId occupant = sitting.Occupant;
    const GravityFrame before = GravityFrameOf(reader, occupant);
    const std::optional<GravityFrame> vehicles = VehicleGravityToOccupant(reader, occupant);
    if (!vehicles || FallAlike(before, *vehicles) || !IsSimulationAuthority(reader)
        || !SetGravityFrame(world, occupant, UnitRotationOf(*vehicles), { "seat", sitting.Seat, tick }))
        return before;

    const GravityFrame after = GravityFrameOf(reader, occupant);
    if (reader.TryGetIfRegistered<LookOrientation>(occupant) == nullptr)
        return after;
    LookOrientation& look = *world.TryGet<LookOrientation>(occupant);
    const AimAngles kept = TurnedLook(look, TurnOfLookBetween(before, after)).Aim;
    ApplyLook(look, kept.Yaw, kept.Pitch);
    world.TryGet<LocalTransform>(occupant)->Value.Rotation = StandingRotation(after, look.Yaw);
    return after;
}

void SeatSystem::LookTheWayTheSeatFaces(World& world, const Sitting& sitting, const GravityFrame& frame)
{
    if (std::as_const(world).TryGetIfRegistered<LookOrientation>(sitting.Occupant) == nullptr)
        return;
    LookOrientation& look = *world.TryGet<LookOrientation>(sitting.Occupant);
    ApplyLook(look, StandingYaw(frame, sitting.Last.Rotation), 0.0f);
    world.TryGet<LocalTransform>(sitting.Occupant)->Value.Rotation = StandingRotation(frame, look.Yaw);
}

void SeatSystem::Place(World& world, Sitting& sitting, const FixedSimTime& time)
{
    const World& reader = world;
    const EntityId occupant = sitting.Occupant;
    const float dt = static_cast<float>(time.DeltaSeconds);
    // First, since their capsule is placed along their up.
    const GravityFrame frame = TakeVehiclesGravity(world, sitting, time.TickIndex);
    const Transform3f seat = VehicleSpaceToOccupant(reader, occupant) * ComposeWorldTransform(reader, sitting.Seat);
    PlaceCharacterCentre(world, Movers, occupant, seat.Position,
                         sitting.IsPlaced ? CharacterPlacement::Continuous : CharacterPlacement::Snapped);
    if (!std::exchange(sitting.IsPlaced, true))
    {
        // Sitting down is itself a snap, which the serial counts.
        sitting.OccupantSerial = RelocationSerialOf(reader, occupant);
        if (sitting.SatDownInPlay)
            LookTheWayTheSeatFaces(world, sitting, frame);
    }

    const float turned = TurnedRound(WorldToFrame(frame, sitting.Last.Rotation), WorldToFrame(frame, seat.Rotation));
    const LookOrientation* look = reader.TryGetIfRegistered<LookOrientation>(occupant);
    if (look != nullptr && turned != 0.0f)
        ApplyLook(*world.TryGet<LookOrientation>(occupant), look->Yaw + turned, look->Pitch);
    if (!reader.HasComponent<AimFacing>(occupant))
        world.TryGet<LocalTransform>(occupant)->Value.Rotation =
            StandingRotation(frame, StandingYaw(frame, seat.Rotation));

    if (reader.TryGetIfRegistered<KinematicState>(occupant) != nullptr)
        world.TryGet<KinematicState>(occupant)->Velocity = (seat.Position - sitting.Last.Position) / dt;
    if (reader.TryGetIfRegistered<SupportState>(occupant) != nullptr)
        *world.TryGet<SupportState>(occupant) = {};
    sitting.Last = seat;
}
