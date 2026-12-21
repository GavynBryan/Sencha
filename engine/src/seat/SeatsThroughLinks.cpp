#include <seat/SeatsThroughLinks.h>

#include <ecs/World.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>

Transform3f VehicleSpaceToOccupant(const World& world, EntityId occupant)
{
    const SeatsThroughLinks* seats = world.TryGetResource<SeatsThroughLinks>();
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    if (seats == nullptr || links == nullptr)
        return Transform3f::Identity();
    const auto found = std::ranges::find(seats->All, occupant, &SeatThroughLink::Occupant);
    const ResolvedLink* link = found != seats->All.end() ? links->Find(found->Entered.Link) : nullptr;
    return link != nullptr ? MappingFrom(*link, found->Entered.Side) : Transform3f::Identity();
}
