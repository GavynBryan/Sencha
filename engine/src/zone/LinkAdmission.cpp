#include <zone/LinkAdmission.h>

#include <ecs/World.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdMint.h>

LinkAdmission AdmitLinkCrossing(const World& world, EntityId entity, const ResolvedLinkEnd& entered,
                                LinkTraveller traveller)
{
    const auto refused = [](LinkCrossingRefusal why) { return LinkAdmission{ .Refusal = why, .Partition = {} }; };
    if (entered.Link == nullptr)
        return refused(LinkCrossingRefusal::DestinationNotResident);
    const ResolvedLink& link = *entered.Link;
    if (traveller == LinkTraveller::Character && !link.Upright)
        return refused(LinkCrossingRefusal::NotUpright);
    if (!LetsTravellerIn(link, entered.Side))
        return refused(LinkCrossingRefusal::Direction);
    const StoragePartitionId stored = world.GetEntityPartition(entity);
    const bool moves = traveller == LinkTraveller::Character && stored != PersistentStoragePartition;
    const StoragePartitionId exit = ExitPartition(link, entered.Side);
    if (moves && exit != stored && HasAuthoredPersistentId(world, entity))
        return refused(LinkCrossingRefusal::AuthoredZoneOwned);
    const ZoneParticipation& arriving = ExitParticipation(link, entered.Side);
    if (!arriving.Physics)
        return refused(LinkCrossingRefusal::DestinationNoPhysics);
    // Stored in the zone it enters, its logic runs only where that zone's does.
    if (moves && !arriving.Logic)
        return refused(LinkCrossingRefusal::DestinationNoLogic);
    return LinkAdmission{ .Refusal = LinkCrossingRefusal::None,
                          .Partition = moves && exit != stored ? std::optional(exit) : std::nullopt };
}
