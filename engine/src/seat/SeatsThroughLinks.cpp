#include <seat/SeatsThroughLinks.h>

#include <ecs/World.h>
#include <seat/SeatRelations.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>

namespace
{
std::optional<LocalCollisionKey> OpeningOccupantIsThrough(const World& world, EntityId occupant)
{
    const SeatsThroughLinks* seats = world.TryGetResource<SeatsThroughLinks>();
    if (seats == nullptr)
        return std::nullopt;
    const auto found = std::ranges::find(seats->All, occupant, &SeatThroughLink::Occupant);
    return found != seats->All.end() ? std::optional(found->Entered) : std::nullopt;
}
} // namespace

Transform3f VehicleSpaceToOccupant(const World& world, EntityId occupant)
{
    const std::optional<LocalCollisionKey> opening = OpeningOccupantIsThrough(world, occupant);
    const ResolvedLinks* links = opening ? world.TryGetResource<ResolvedLinks>() : nullptr;
    const ResolvedLink* link = links != nullptr ? links->Find(opening->Link) : nullptr;
    return link != nullptr ? MappingFrom(*link, opening->Side) : Transform3f::Identity();
}

std::optional<GravityFrame> VehicleGravityToOccupant(const World& world, EntityId occupant)
{
    const EntityId body = FallingBodyUnder(world, SeatOf(world, occupant));
    if (!body.IsValid())
        return std::nullopt;
    return GravityFramePast(world, OpeningOccupantIsThrough(world, occupant), GravityFrameOfRoot(world, body));
}
