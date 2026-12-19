#include <seat/SeatSystem.h>

#include <app/GameContexts.h>
#include <controller/LookOrientation.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputActionSource.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/LocomotionMode.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <physics/CharacterMoverPool.h>
#include <physics/components/VehicleControls.h>
#include <seat/SeatDriving.h>
#include <seat/SeatRelations.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
// Radians about world up that what faced `from` and now faces `to` has gone round. By its heading, since the
// turns between ticks of what leans do not add up to where it heads.
float TurnedRound(const Quatf& from, const Quatf& to)
{
    constexpr float kSteep = 0.9f;
    const auto isSteep = [](const Quatf& facing) {
        return std::abs(facing.RotateVector(Vec3d::Forward()).Y) > kSteep;
    };
    // A nose that goes past straight up heads the other way at once, and nobody has turned round.
    if (isSteep(from) || isSteep(to))
        return YawAboutWorldUp(to * from.Inverse());
    return std::remainder(YawAboutWorldUp(to) - YawAboutWorldUp(from), 2.0f * std::numbers::pi_v<float>);
}

void SitDown(World& world, EntityId character)
{
    const LocomotionModeRegistry* modes = std::as_const(world).TryGetResource<LocomotionModeRegistry>();
    const LocomotionModeEntry* seated = modes != nullptr ? modes->Find(kSeatedMode) : nullptr;
    if (seated == nullptr)
        return;
    const CharacterMovement* movement = std::as_const(world).TryGetIfRegistered<CharacterMovement>(character);
    // A save keeps the mode and not what the mode holds.
    if (movement != nullptr && movement->Mode == seated->Id)
        seated->EnterSession(world, character);
    else
        (void)RequestLocomotionMode(world, character, seated->Id, ModeRequestClass::Forced);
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
                 .SeatSerial = RelocationSerialOf(world, host.IsValid() ? host : claim.Seat),
                 .Last = ComposeWorldTransform(world, claim.Seat) };
    if (!hasSat || before->Seat != claim.Seat)
        return now;
    // The vehicle went, or a portal or a teleport took one from the other.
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
            if (seat == nullptr || !seat->Drives || !reader.HasComponent<InputActionSourceRef>(sitting.Occupant))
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

void SeatSystem::Physics(PhysicsContext& ctx)
{
    const float dt = static_cast<float>(ctx.Time.DeltaSeconds);
    for (Sitting& sitting : Sittings)
        if (dt > 0.0f && std::as_const(ctx.Entities).TryGet<SeatOccupancy>(sitting.Occupant) != nullptr
            && ctx.Entities.IsAlive(sitting.Seat))
            Place(ctx.Entities, sitting, dt);
}

void SeatSystem::Place(World& world, Sitting& sitting, float dt)
{
    const World& reader = world;
    const EntityId occupant = sitting.Occupant;
    const Transform3f seat = ComposeWorldTransform(reader, sitting.Seat);
    PlaceCharacterCentre(world, Movers, occupant, seat.Position,
                         sitting.IsPlaced ? CharacterPlacement::Continuous : CharacterPlacement::Snapped);
    // Sitting down is itself a snap, which the serial counts.
    if (!std::exchange(sitting.IsPlaced, true))
        sitting.OccupantSerial = RelocationSerialOf(reader, occupant);

    const float turned = TurnedRound(sitting.Last.Rotation, seat.Rotation);
    const LookOrientation* look = reader.TryGetIfRegistered<LookOrientation>(occupant);
    if (look != nullptr && turned != 0.0f)
        ApplyLook(*world.TryGet<LookOrientation>(occupant), look->Yaw + turned, look->Pitch);
    if (!reader.HasComponent<AimFacing>(occupant))
        world.TryGet<LocalTransform>(occupant)->Value.Rotation =
            Quatf::FromAxisAngle(Vec3d::Up(), YawAboutWorldUp(seat.Rotation));

    if (reader.TryGetIfRegistered<KinematicState>(occupant) != nullptr)
        world.TryGet<KinematicState>(occupant)->Velocity = (seat.Position - sitting.Last.Position) / dt;
    if (reader.TryGetIfRegistered<SupportState>(occupant) != nullptr)
        *world.TryGet<SupportState>(occupant) = {};
    sitting.Last = seat;
}
