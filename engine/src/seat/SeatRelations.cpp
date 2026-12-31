#include <seat/SeatRelations.h>

#include <ecs/World.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <seat/Seat.h>
#include <world/transform/NearestAbove.h>

EntityId SeatOf(const World& world, EntityId occupant)
{
    const SeatOccupancy* sits = world.TryGetIfRegistered<SeatOccupancy>(occupant);
    const EntityId seat = sits != nullptr ? ResolvePersistableRef(world, sits->Seat) : EntityId{};
    return world.IsAlive(seat) ? seat : EntityId{};
}

EntityId OccupantOf(const World& world, EntityId seat)
{
    EntityId found{};
    if (!world.IsRegistered<SeatOccupancy>() || !world.IsAlive(seat))
        return found;
    world.ForEachComponent<SeatOccupancy>([&](EntityId occupant, const SeatOccupancy& sits) {
        if (ResolvePersistableRef(world, sits.Seat) == seat)
            found = occupant;
    });
    return found;
}

std::vector<EntityId> OccupantsOn(const World& world, EntityId host)
{
    std::vector<EntityId> occupants;
    if (!world.IsRegistered<SeatOccupancy>() || !world.IsAlive(host))
        return occupants;
    world.ForEachComponent<SeatOccupancy>([&](EntityId occupant, const SeatOccupancy&) {
        if (const EntityId seat = SeatOf(world, occupant); seat.IsValid() && HostOf(world, seat) == host)
            occupants.push_back(occupant);
    });
    return occupants;
}

EntityId HostOf(const World& world, EntityId seat)
{
    return NearestAtOrAbove(world, seat, [&](EntityId at) {
        const Collider* collider = world.TryGetIfRegistered<Collider>(at);
        return collider != nullptr && !collider->IsTrigger;
    });
}

EntityId FallingBodyUnder(const World& world, EntityId seat)
{
    const EntityId body = NearestAtOrAbove(
        world, seat, [&](EntityId at) { return world.TryGetIfRegistered<RigidBody>(at) != nullptr; });
    return body.IsValid() && world.TryGet<RigidBody>(body)->Motion == BodyMotion::Dynamic ? body : EntityId{};
}

std::vector<EntityId> SeatsOn(const World& world, EntityId target)
{
    if (world.TryGetIfRegistered<Seat>(target) != nullptr)
        return { target };
    std::vector<EntityId> seats;
    if (world.IsRegistered<Seat>() && world.IsAlive(target))
        world.ForEachComponent<Seat>([&](EntityId seat, const Seat&) {
            if (HostOf(world, seat) == target)
                seats.push_back(seat);
        });
    return seats;
}
