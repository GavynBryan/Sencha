#include <seat/SeatVerbs.h>

#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <movement/components/CharacterMovement.h>
#include <physics/CharacterMoverPool.h>
#include <physics/components/CharacterController.h>
#include <seat/Seat.h>
#include <seat/SeatExit.h>
#include <seat/SeatRelations.h>
#include <world/GravityFrame.h>
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

VerbRefusal<SeatRefusal> SeatOperations::Enter(EntityId occupant, EntityId seat)
{
    World& world = *Entities;
    const World& reader = world;
    if (!world.IsAlive(occupant) || !world.IsAlive(seat) || !world.IsRegistered<SeatOccupancy>())
        return VerbAdmission::InvalidArguments;
    if (reader.TryGetIfRegistered<CharacterMovement>(occupant) == nullptr
        || reader.TryGetIfRegistered<CharacterController>(occupant) == nullptr)
        return SeatRefusal::NotCharacter;
    if (Seated(occupant))
        return SeatRefusal::AlreadySeated;
    std::vector<EntityId> seats = SeatsOn(reader, seat);
    if (seats.empty())
        return SeatRefusal::NoSeat;
    std::erase_if(seats, [&](EntityId taken) { return OccupantOf(reader, taken).IsValid(); });
    if (seats.empty())
        return SeatRefusal::Taken;

    const Vec3d from = ComposeWorldTransform(reader, occupant).Position;
    const EntityId chosen = *std::ranges::min_element(seats, {}, [&](EntityId free) {
        return std::pair(!reader.TryGet<Seat>(free)->Drives,
                         (ComposeWorldTransform(reader, free).Position - from).SqrMagnitude());
    });
    world.AddComponent<SeatOccupancy>(occupant, SeatOccupancy{ MakePersistableRef(world, chosen) });
    if (reader.TryGetIfRegistered<LookOrientation>(occupant) != nullptr)
        ApplyLook(*world.TryGet<LookOrientation>(occupant),
                  StandingYaw(GravityFrameOf(reader, occupant), ComposeWorldTransform(reader, chosen).Rotation), 0.0f);
    return SeatRefusal::None;
}

VerbRefusal<SeatRefusal> SeatOperations::Leave(EntityId occupant)
{
    World& world = *Entities;
    if (!Seated(occupant))
        return SeatRefusal::NotSeated;
    // A seat that is not here holds no one in.
    if (const EntityId seat = SeatOf(world, occupant); seat.IsValid())
    {
        const std::optional<Vec3d> exit = ExitFrom(world, *Movers, occupant, seat);
        if (!exit)
            return SeatRefusal::NoRoom;
        PlaceCharacterCentre(world, Movers, occupant, *exit, CharacterPlacement::Snapped);
    }
    world.RemoveComponent<SeatOccupancy>(occupant);
    return SeatRefusal::None;
}

bool SeatOperations::Seated(EntityId occupant) const
{
    return Entities->HasComponent<SeatOccupancy>(occupant);
}
