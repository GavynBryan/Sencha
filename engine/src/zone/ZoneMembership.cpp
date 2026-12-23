#include <zone/ZoneMembership.h>

#include <core/logging/Logger.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <world/SimulationAuthority.h>
#include <world/held/Held.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/DockCrossing.h>
#include <zone/WorldPartitionIndex.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneRules.h>

#include <algorithm>
#include <optional>

namespace
{
    template <typename T>
    bool ChunkHas(const auto& view)
    {
        return !view.template TryRead<T>().empty();
    }

    struct DockAdmission
    {
        const RuntimeWorld* Runtime = nullptr;
        const FrameZoneView* Zones = nullptr;
        EntityId Entity{};
        const ZoneCrossingRow* Row = nullptr;
    };

    // The dock end as an entity entering it meets it: the zone past it as `zones` holds it this frame.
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

    CrossingAdmission AdmitThroughDock(const void* context, const DockEndpoint& dock)
    {
        const DockAdmission& asked = *static_cast<const DockAdmission*>(context);
        return AdmitCrossing(asked.Runtime->Entities(), asked.Entity, *asked.Row,
                             CrossingEndOf(*asked.Runtime, *asked.Zones, dock));
    }
}

struct ZoneTraversalTable::Queries
{
    explicit Queries(World& world) : Roots(world) {}
    Query<Read<WorldTransform>> Roots;
};

ZoneTraversalTable::ZoneTraversalTable() = default;
ZoneTraversalTable::~ZoneTraversalTable() = default;
ZoneTraversalTable::ZoneTraversalTable(ZoneTraversalTable&&) noexcept = default;
ZoneTraversalTable& ZoneTraversalTable::operator=(ZoneTraversalTable&&) noexcept = default;

void ZoneTraversalTable::Seed(EntityId entity, Vec3d position)
{
    Seeds.push_back(Entry{ entity, position, {} });
}

void ZoneTraversalTable::Reseed(EntityId entity, Vec3d position)
{
    const auto at = std::find_if(Placed.begin(), Placed.end(), [&](const Entry& entry) { return entry.Entity == entity; });
    if (at != Placed.end())
        at->Position = position;
    else
        Placed.push_back(Entry{ entity, position, {} });
}

const ZoneTraversalTable::Entry* ZoneTraversalTable::Find(const std::vector<Entry>& table, EntityId entity) const
{
    const auto at = std::lower_bound(table.begin(), table.end(), entity,
                                     [](const Entry& entry, EntityId key) { return entry.Entity < key; });
    return at != table.end() && at->Entity == entity ? &*at : nullptr;
}

void ZoneTraversalTable::Advance(RuntimeWorld& runtime, const WorldPartitionIndex& index,
                                 const FrameZoneView& zones, const Logger* log)
{
    World& world = runtime.Entities();
    Last = {};
    if (!IsSimulationAuthority(world) || !world.IsRegistered<WorldTransform>())
    {
        Seeds.clear();
        Placed.clear();
        return;
    }
    if (!Cached)
        Cached = std::make_unique<Queries>(world);

    Swept.Clear();
    for (const StoragePartitionId partition : zones.Physics.Members())
        if (runtime.FindPartition(partition) != nullptr)
            Swept.Add(partition);
    for (const StoragePartitionId partition : zones.Logic.Members())
        if (runtime.FindPartition(partition) != nullptr)
            Swept.Add(partition);

    std::sort(Seeds.begin(), Seeds.end(), [](const Entry& a, const Entry& b) { return a.Entity < b.Entity; });
    std::sort(Placed.begin(), Placed.end(), [](const Entry& a, const Entry& b) { return a.Entity < b.Entity; });
    Previous.swap(Current);
    Current.clear();
    Transfers.clear();
    Placements.clear();

    const ZoneRules& rules = EnsureZoneRules(world);
    const bool parents = world.IsRegistered<Parent>();
    const bool held = world.IsRegistered<Held>();
    Cached->Roots.ForEachChunkIn(Swept, [&](auto& view) {
        if ((parents && ChunkHas<Parent>(view)) || (held && ChunkHas<Held>(view)))
            return;
        Rows.resize(view.Count());
        if (!ClassifyZoneCrossings(world, rules, view, Rows))
            return;

        const RuntimeZoneRecord* zone = runtime.FindPartition(view.Partition());
        const auto transforms = view.template Read<WorldTransform>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const ZoneCrossingRule rule = Rows[row].Rule;
            if (rule != ZoneCrossingRule::Crosses && rule != ZoneCrossingRule::HomeBound)
                continue;

            ++Last.Candidates;
            const EntityId entity = view.Entity(row);
            const Vec3d position = transforms[row].Value.Position;
            Entry reseeded;
            const Entry* previous = Find(Previous, entity);
            if (const Entry* placed = Find(Placed, entity))
            {
                reseeded = Entry{ entity, placed->Position, previous != nullptr ? previous->Suppressed : DockId{} };
                previous = &reseeded;
            }
            if (previous == nullptr)
                previous = Find(Seeds, entity);
            if (previous == nullptr)
            {
                ++Last.Unseeded;
                Current.push_back(Entry{ entity, position, {} });
                continue;
            }
            if (previous->Position == position)
            {
                Current.push_back(*previous);
                continue;
            }

            ++Last.Swept;
            ZoneTraversalState state{ previous->Position, previous->Suppressed };
            const DockAdmission asked{ .Runtime = &runtime, .Zones = &zones, .Entity = entity, .Row = &Rows[row] };
            const DockCrossingOptions options{
                .CapsuleRadius = Rows[row].CapsuleRadius,
                .CapsuleHalfHeight = Rows[row].CapsuleHalfHeight,
                .CapsuleUp = Rows[row].CapsuleUp,
                .Admit = &AdmitThroughDock,
                .AdmitContext = &asked,
            };
            const DockTraversalResult result = AdvanceZoneTraversal(zone->Id, state, index, position, options);
            Last.PlaneTests += result.PlaneTests;

            if (result.CapReached)
            {
                ++Last.CapReached;
                if (CapLog.Record() && log != nullptr)
                    log->Warn("An entity crossed more than {} docks in one tick and stays in the last zone it reached",
                              kMaxDockCrossingsPerSweep);
            }
            if (result.Transfer.has_value())
                Transfers.push_back(ZoneTransfer{ entity, *result.Transfer });
            if (result.Refusal != CrossingRefusal::None)
                Placements.push_back(Placement{ entity, result.SafeSourcePosition });
            Current.push_back(Entry{ entity, state.From.value_or(position), state.Suppressed });
        }
    });
    Seeds.clear();
    Placed.clear();
    std::sort(Current.begin(), Current.end(), [](const Entry& a, const Entry& b) { return a.Entity < b.Entity; });

    CapReachedSum += Last.CapReached;
    if (const auto ended = CapLog.EndPeriod(); ended.has_value() && log != nullptr)
        log->Warn("Dock crossings are within the per-tick cap again after {} ticks over it", ended->Periods);

    Outcomes.resize(Transfers.size());
    runtime.MoveEntitiesToZones(Transfers, Outcomes);
    Last.Transfers = static_cast<std::uint32_t>(
        std::count(Outcomes.begin(), Outcomes.end(), ZoneTransferOutcome::Moved));
    for (const Placement& placement : Placements)
        if (PlaceEntity(world, placement.Entity, placement.Position) == PlacementOutcome::Placed)
            ++Last.Placements;
}

void ZoneTraversalTable::Idle()
{
    Last = {};
    Seeds.clear();
    Placed.clear();
    Previous.clear();
    Current.clear();
}

ZoneTraversalTable& EnsureZoneTraversalTable(World& world)
{
    return world.HasResource<ZoneTraversalTable>() ? world.GetResource<ZoneTraversalTable>()
                                                   : world.AddResource<ZoneTraversalTable>();
}

void SeedZoneTraversal(World& world, EntityId entity, Vec3d position)
{
    EnsureZoneTraversalTable(world).Seed(entity, position);
}

void ReseedZoneTraversal(World& world, EntityId entity, const Vec3d& position)
{
    if (ZoneTraversalTable* table = world.TryGetResource<ZoneTraversalTable>())
        table->Reseed(entity, position);
}
