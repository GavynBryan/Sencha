#include <zone/CrossingAdmission.h>

#include <ecs/World.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/relocation/Relocation.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneRules.h>

#include <cassert>
#include <span>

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
        .Entered = entered.Side,
        .Directions = link.Directions,
        .Upright = link.Upright,
        .ExitZone = entered.Side == DockSide::A ? link.ZoneB : link.ZoneA,
        .ExitPartition = ExitPartition(link, entered.Side),
        .ExitParticipation = ExitParticipation(link, entered.Side),
    };
}

CrossingEnd CrossingEndOf(const RuntimeWorld& runtime, const FrameZoneView& zones, const DockEndpoint& entered)
{
    CrossingEnd end{ .Entered = entered.Side, .Directions = entered.Directions, .ExitZone = entered.OtherZone };
    const RuntimeZoneRecord* exit = runtime.FindZone(entered.OtherZone);
    if (exit == nullptr || exit->State != RuntimeZoneLoadState::Resident)
        return end;
    end.ExitPartition = exit->Partition;
    end.ExitParticipation = ZoneParticipation{ .Visible = zones.Visible.Contains(exit->Partition),
                                               .Physics = zones.Physics.Contains(exit->Partition),
                                               .Logic = zones.Logic.Contains(exit->Partition),
                                               .Audio = zones.Audio.Contains(exit->Partition) };
    return end;
}

CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const ZoneCrossingRow& row,
                                const CrossingEnd& entered)
{
    const auto refused = [](CrossingRefusal why) { return CrossingAdmission{ .Refusal = why }; };
    if (!entered.ExitPartition.has_value())
        return refused(CrossingRefusal::DestinationNotResident);
    if (row.Upright && !entered.Upright)
        return refused(CrossingRefusal::NotUpright);
    if (!LetsTravellerIn(entered.Entered, entered.Directions))
        return refused(CrossingRefusal::Direction);
    const StoragePartitionId stored = world.GetEntityPartition(entity);
    const bool leavesItsZone = stored != PersistentStoragePartition && *entered.ExitPartition != stored;
    if (leavesItsZone && row.Rule == ZoneCrossingRule::HomeBound)
        return refused(CrossingRefusal::BoundToZone);
    if (!entered.ExitParticipation.Physics)
        return refused(CrossingRefusal::DestinationNoPhysics);
    const bool moves = leavesItsZone && row.Rule == ZoneCrossingRule::Crosses;
    if (moves && row.CarriesLogic && !entered.ExitParticipation.Logic)
        return refused(CrossingRefusal::DestinationNoLogic);
    if (moves && ZoneTransferRefusal(world, entity).has_value())
        return refused(CrossingRefusal::TransferRefused);
    return CrossingAdmission{ .Refusal = CrossingRefusal::None,
                              .Transfer = moves ? std::optional(entered.ExitZone) : std::nullopt };
}

CrossingAdmission AdmitCrossing(const World& world, EntityId entity, const CrossingEnd& entered)
{
    const ZoneRules* rules = world.TryGetResource<ZoneRules>();
    return AdmitCrossing(world, entity, ClassifyZoneCrossing(world, rules != nullptr ? *rules : ZoneRules{}, entity),
                         entered);
}

bool CommitCrossing(World& world, EntityId entity, const CrossingAdmission& admitted,
                    const RigidRelocation& relocation)
{
    if (RelocateEntity(world, entity, relocation).Outcome != RelocationOutcome::Relocated)
        return false;
    // A client mirrors the zone the authority stores the entity in.
    if (!admitted.Transfer.has_value() || !IsSimulationAuthority(world))
        return true;
    const ZoneTransfer transfer{ entity, *admitted.Transfer };
    ZoneTransferOutcome outcome = ZoneTransferOutcome::Gone;
    MoveEntitiesToZones(world, std::span(&transfer, 1), std::span(&outcome, 1));
    assert(outcome == ZoneTransferOutcome::Moved && "the admission checked this transfer");
    return outcome == ZoneTransferOutcome::Moved;
}
