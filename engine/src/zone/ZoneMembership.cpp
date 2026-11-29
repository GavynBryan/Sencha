#include <zone/ZoneMembership.h>

#include <core/logging/Logger.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <movement/components/CharacterMovement.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
#include <world/SimulationAuthority.h>
#include <world/held/Held.h>
#include <world/relocation/EntityPlacement.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossesZones.h>
#include <zone/DockCrossing.h>
#include <zone/WorldPartitionIndex.h>

#include <algorithm>
#include <optional>

namespace
{
    enum class CrossingRule : std::uint8_t
    {
        Never,
        Crosses,
        // Refused at the plane and put back on its own side.
        Stays,
    };

    template <typename T>
    bool ChunkHas(const auto& view)
    {
        return !view.template TryRead<T>().empty();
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
        return;
    }
    if (!Cached)
        Cached = std::make_unique<Queries>(world);

    Swept.Clear();
    ResidentPhysics.clear();
    for (const StoragePartitionId partition : zones.Physics.Members())
        if (const RuntimeZoneRecord* record = runtime.FindPartition(partition))
        {
            ResidentPhysics.push_back(record->Id);
            Swept.Add(partition);
        }
    for (const StoragePartitionId partition : zones.Logic.Members())
        if (runtime.FindPartition(partition) != nullptr)
            Swept.Add(partition);

    std::sort(Seeds.begin(), Seeds.end(), [](const Entry& a, const Entry& b) { return a.Entity < b.Entity; });
    Previous.swap(Current);
    Current.clear();
    Transfers.clear();
    Placements.clear();

    const bool parents = world.IsRegistered<Parent>();
    const bool held = world.IsRegistered<Held>();
    const bool tagged = world.IsRegistered<CrossesZones>();
    Cached->Roots.ForEachChunkIn(Swept, [&](auto& view) {
        if ((parents && ChunkHas<Parent>(view)) || (held && ChunkHas<Held>(view)))
            return;
        const auto bodies = view.template TryRead<RigidBody>();
        const auto flights = view.template TryRead<ProjectileFlight>();
        const bool character = ChunkHas<CharacterMovement>(view);
        const bool crosses = tagged && view.Count() > 0 && world.HasComponent<CrossesZones>(view.Entity(0));
        if (bodies.empty() && flights.empty() && !character && !crosses)
            return;

        const RuntimeZoneRecord* zone = runtime.FindPartition(view.Partition());
        const auto transforms = view.template Read<WorldTransform>();
        const auto capsules = view.template TryRead<CharacterController>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            CrossingRule rule = CrossingRule::Never;
            if (!bodies.empty())
                rule = bodies[row].Motion == BodyMotion::Dynamic ? CrossingRule::Crosses : CrossingRule::Never;
            else if (!flights.empty())
                rule = flights[row].EndTick == 0 ? CrossingRule::Crosses : CrossingRule::Never;
            else if (character)
                rule = crosses ? CrossingRule::Crosses : CrossingRule::Stays;
            else if (crosses)
                rule = CrossingRule::Crosses;
            if (rule == CrossingRule::Never)
                continue;

            ++Last.Candidates;
            const EntityId entity = view.Entity(row);
            const Vec3d position = transforms[row].Value.Position;
            const Entry* previous = Find(Previous, entity);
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
            DockCrossingOptions options{
                .ResidentPhysicsZones = ResidentPhysics,
                .RequireResidentDestination = true,
                .MaxCrossings = rule == CrossingRule::Crosses ? kMaxDockCrossingsPerSweep : 1u,
            };
            if (!capsules.empty())
            {
                options.CapsuleRadius = capsules[row].Radius;
                options.CapsuleHalfHeight = std::max(0.0f, capsules[row].Height * 0.5f - capsules[row].Radius);
            }
            const DockTraversalResult result = AdvanceZoneTraversal(zone->Id, state, index, position, options);
            Last.PlaneTests += result.PlaneTests;

            if (rule == CrossingRule::Stays && result.Status != DockTraversalStatus::None)
            {
                Placements.push_back(Placement{ entity, result.SafeSourcePosition });
                Current.push_back(Entry{ entity, result.SafeSourcePosition, previous->Suppressed });
                continue;
            }
            if (result.CapReached)
            {
                ++Last.CapReached;
                if (CapLog.Record() && log != nullptr)
                    log->Warn("An entity crossed more than {} docks in one tick and stays in the last zone it reached",
                              kMaxDockCrossingsPerSweep);
            }
            if (const ZoneId reached = ZoneReached(zone->Id, result); reached != zone->Id)
                Transfers.push_back(ZoneTransfer{ entity, reached });
            if (result.Status == DockTraversalStatus::BlockedDestinationNotReady)
                Placements.push_back(Placement{ entity, result.SafeSourcePosition });
            Current.push_back(Entry{ entity, state.From.value_or(position), state.Suppressed });
        }
    });
    Seeds.clear();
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

ZoneTraversalTable& EnsureZoneTraversalTable(World& world)
{
    return world.HasResource<ZoneTraversalTable>() ? world.GetResource<ZoneTraversalTable>()
                                                   : world.AddResource<ZoneTraversalTable>();
}

void SeedZoneTraversal(World& world, EntityId entity, Vec3d position)
{
    EnsureZoneTraversalTable(world).Seed(entity, position);
}
