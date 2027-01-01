#include <zone/CrossingAdmission.h>

#include <ecs/World.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/ZoneTransfer.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneRules.h>

#include <cassert>

const char* CrossingRefusalName(CrossingRefusal refusal)
{
    switch (refusal)
    {
    case CrossingRefusal::None: return "none";
    case CrossingRefusal::DestinationNotResident: return "destination not resident";
    case CrossingRefusal::NotUpright: return "not upright";
    case CrossingRefusal::Direction: return "one way";
    case CrossingRefusal::DestinationNoPhysics: return "destination has no physics";
    case CrossingRefusal::DestinationNoLogic: return "destination has no logic";
    case CrossingRefusal::BoundToZone: return "bound to its zone";
    case CrossingRefusal::TransferRefused: return "transfer refused";
    case CrossingRefusal::ReverseBeforeClear: return "reverse before clearing";
    case CrossingRefusal::RelocationRefused: return "relocation refused";
    case CrossingRefusal::ExitBlocked: return "exit blocked";
    case CrossingRefusal::NoLocalCollision: return "no local collision";
    case CrossingRefusal::Count: break;
    }
    return "unknown";
}

CrossingEnd CrossingEndOf(const ResolvedLinkEnd& entered)
{
    if (entered.Link == nullptr)
        return CrossingEnd{ .Entered = entered.Side };
    const ResolvedLink& link = *entered.Link;
    return CrossingEnd{
        .Link = link.Id,
        .Entered = entered.Side,
        .Directions = link.Directions,
        .Upright = link.Upright,
        .ExitZone = entered.Side == DockSide::A ? link.ZoneB : link.ZoneA,
        .ExitPartition = ExitPartition(link, entered.Side),
        .ExitParticipation = ExitParticipation(link, entered.Side),
    };
}

namespace
{
    bool LeavesItsZone(const World& world, EntityId entity, const CrossingEnd& entered)
    {
        const StoragePartitionId stored = world.GetEntityPartition(entity);
        return entered.ExitPartition.has_value() && stored != PersistentStoragePartition
            && *entered.ExitPartition != stored;
    }

    ZoneCrossingRow ClassifiedByWorld(const World& world, EntityId entity)
    {
        const ZoneRules* rules = world.TryGetResource<ZoneRules>();
        assert(rules != nullptr
               && "a crossing is admitted by the World's ZoneRules: RegisterEngineZoneRules installs them");
        return rules != nullptr ? ClassifyZoneCrossing(world, *rules, entity) : ZoneCrossingRow{};
    }
}

CrossingRefusal CrossingRefusalEverywhere(const World& world, EntityId entity, const ZoneCrossingRow& row,
                                          const CrossingEnd& entered)
{
    if (row.Upright && !entered.Upright)
        return CrossingRefusal::NotUpright;
    if (!LetsTravellerIn(entered.Entered, entered.Directions))
        return CrossingRefusal::Direction;
    if (!LeavesItsZone(world, entity, entered))
        return CrossingRefusal::None;
    if (row.Rule == ZoneCrossingRule::HomeBound)
        return CrossingRefusal::BoundToZone;
    if (row.Rule == ZoneCrossingRule::Crosses && ZoneTransferRefusal(world, entity).has_value())
        return CrossingRefusal::TransferRefused;
    return CrossingRefusal::None;
}

CrossingRefusal CrossingRefusalEverywhere(const World& world, EntityId entity, const CrossingEnd& entered)
{
    return CrossingRefusalEverywhere(world, entity, ClassifiedByWorld(world, entity), entered);
}

CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const ZoneCrossingRow& row,
                                const CrossingEnd& entered)
{
    const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
    if (!entered.ExitPartition.has_value())
        return refused(CrossingRefusal::DestinationNotResident);
    if (const CrossingRefusal why = CrossingRefusalEverywhere(world, entity, row, entered);
        why != CrossingRefusal::None)
        return refused(why);
    if (!entered.ExitParticipation.Physics)
        return refused(CrossingRefusal::DestinationNoPhysics);
    const bool moves = row.Rule == ZoneCrossingRule::Crosses && LeavesItsZone(world, entity, entered);
    // Where the authority runs a zone's logic is not something a client's own participation says.
    const bool authority = IsSimulationAuthority(world);
    if (authority && moves && row.CarriesLogic && !entered.ExitParticipation.Logic)
        return refused(CrossingRefusal::DestinationNoLogic);
    return CrossingAdmission{ .Refusal = CrossingRefusal::None,
                              .Transfer = moves && authority ? std::optional(entered.ExitZone) : std::nullopt };
}

CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const CrossingEnd& entered)
{
    return AdmitCrossing(world, entity, ClassifiedByWorld(world, entity), entered);
}

void RecordStandingZone(World& world, std::span<const EntityId> group, const CrossingEnd& entered,
                        const CrossingAdmission& admitted)
{
    if (group.empty())
        return;
    DisplacedEntities* displaced = world.TryGetResource<DisplacedEntities>();
    const EntityId root = group.front();
    const StoragePartitionId stored = world.GetEntityPartition(root);
    const bool standsWhereStored = admitted.Transfer.has_value() || !entered.ExitPartition.has_value()
        || stored == PersistentStoragePartition || stored == *entered.ExitPartition;
    if (standsWhereStored)
    {
        if (displaced != nullptr)
            displaced->Forget(root);
        return;
    }
    if (displaced == nullptr)
        displaced = &world.AddResource<DisplacedEntities>();
    (void)displaced->Record(world, group, entered.ExitZone, *entered.ExitPartition);
}

GravityFrame GravityFramePast(const ResolvedLink& link, DockSide entered, const GravityFrame& before)
{
    return link.Gravity == LinkGravity::Carried ? CarriedGravityFrame(before, MappingFrom(link, entered).Rotation) : before;
}

GravityFrame GravityFramePast(const World& world, const std::optional<LocalCollisionKey>& entered,
                              const GravityFrame& before)
{
    const ResolvedLinks* links = entered ? world.TryGetResource<ResolvedLinks>() : nullptr;
    const ResolvedLink* link = links != nullptr ? links->Find(entered->Link) : nullptr;
    return link != nullptr ? GravityFramePast(*link, entered->Side, before) : before;
}

RigidRelocation RelocationThrough(const World& world, const ResolvedLink& link, DockSide entered)
{
    RigidRelocation relocation{ .Mapping = MappingFrom(link, entered) };
    if (link.Gravity == LinkGravity::Carried)
    {
        const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
        relocation.GravityCarriedBy = GravityFrameCause{ .Name = "link",
                                                         .Source = link.Link,
                                                         .Tick = relocations != nullptr ? relocations->CurrentTick() : 0 };
    }
    return relocation;
}

RelocationResult RelocateThroughLink(World& world, EntityId root, const RigidRelocation& relocation,
                                     const CrossingEnd& entered, const CrossingAdmission& admitted)
{
    RelocationResult relocated = RelocateEntity(world, root, relocation);
    if (relocated.Outcome != RelocationOutcome::Relocated)
        return relocated;
    RecordStandingZone(world, relocated.Group, entered, admitted);
    RecordLinkExit(world, root, entered);
    return relocated;
}
