#include <zone/WorldPartitionValidation.h>

#include <core/containers/GraphWalk.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace
{

std::string Hex(uint64_t value)
{
    return std::format("{:016x}", value);
}

bool IsFinitePositiveAabb(const Aabb3d& bounds)
{
    constexpr float kMinimumExtent = 1.0e-4f;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!std::isfinite(bounds.Min[axis]) || !std::isfinite(bounds.Max[axis])
            || bounds.Max[axis] - bounds.Min[axis] <= kMinimumExtent)
            return false;
    }
    return true;
}

// Human-legible reference for a message: the authored name when set, else the
// hex id. Messages are baked at validation time, so a rename that re-runs
// validation re-renders them with the new name.
std::string TransitionLabel(const WorldPartitionManifest& manifest,
                            const TransitionRecord& transition)
{
    if (!transition.Name.empty())
        return transition.Name;
    return std::format("{} -> {}", ZoneDisplayName(manifest, transition.From),
                       ZoneDisplayName(manifest, transition.To));
}

void AppendSortedBySourceId(std::vector<ContentRiskRecord>& records,
                            std::vector<ContentRiskRecord> ruleRecords)
{
    std::sort(ruleRecords.begin(), ruleRecords.end(),
              [](const ContentRiskRecord& a, const ContentRiskRecord& b)
              { return a.SourceId < b.SourceId; });
    for (ContentRiskRecord& record : ruleRecords)
        records.push_back(std::move(record));
}

void AppendDuplicateIds(std::vector<ContentRiskRecord>& records,
                        std::vector<uint64_t> ids,
                        ContentRiskSourceKind kind,
                        const char* typeName)
{
    std::sort(ids.begin(), ids.end());
    for (size_t i = 1; i < ids.size(); ++i)
    {
        if (ids[i] != ids[i - 1])
            continue;
        records.push_back({
            .Severity = ContentRiskSeverity::Error,
            .Kind = kind,
            .SourceId = ids[i],
            .RuleId = "partition.id.duplicate",
            .Message = std::format("duplicate {} id {}", typeName, Hex(ids[i])),
        });
        // Skip further copies of the same value: one record per duplicated id.
        while (i + 1 < ids.size() && ids[i + 1] == ids[i])
            ++i;
    }
}

// Where a traveller in `zone` can go next.
std::vector<ZoneId> ZonesNextTo(ZoneId zone, const WorldPartitionManifest& manifest, const WorldPartitionIndex& index)
{
    std::vector<ZoneId> zones;
    for (const uint32_t edge : index.Outgoing(zone))
        zones.push_back(manifest.Transitions[edge].To);
    for (const uint32_t edge : index.Incoming(zone))
        if (!manifest.Transitions[edge].Flags.OneWay)
            zones.push_back(manifest.Transitions[edge].From);
    for (const DockEndpoint& endpoint : index.DocksFrom(zone))
        if (LetsTravellerIn(endpoint.Side, endpoint.Directions))
            zones.push_back(endpoint.OtherZone);
    for (const LinkEndpoint& endpoint : index.LinksFrom(zone))
        if (LetsTravellerIn(endpoint.Side, endpoint.Directions))
            zones.push_back(endpoint.OtherZone);
    return zones;
}

// A graph with an explicit Radius > 0 override streams by proximity, not authored edges, so reaching
// one of its zones reaches them all. An inherited radius is not in the manifest, so it is not seen here.
void JoinZonesStreamedByRadius(const WorldPartitionManifest& manifest, std::vector<std::vector<size_t>>& next)
{
    for (const GraphRecord& graph : manifest.Graphs)
    {
        if (!graph.Streaming.Radius || *graph.Streaming.Radius <= 0.0)
            continue;
        std::optional<size_t> previous;
        for (size_t i = 0; i < manifest.Zones.size(); ++i)
        {
            if (manifest.Zones[i].Graph != graph.Id)
                continue;
            if (previous)
            {
                next[*previous].push_back(i);
                next[i].push_back(*previous);
            }
            previous = i;
        }
    }
}

std::unordered_set<ZoneId> ZonesReachedFromStart(const WorldPartitionManifest& manifest,
                                                 const WorldPartitionIndex& index)
{
    std::unordered_map<ZoneId, size_t> indexOf;
    for (size_t i = 0; i < manifest.Zones.size(); ++i)
        indexOf.emplace(manifest.Zones[i].Id, i);
    std::vector<std::vector<size_t>> next(manifest.Zones.size());
    for (size_t i = 0; i < next.size(); ++i)
        for (const ZoneId zone : ZonesNextTo(manifest.Zones[i].Id, manifest, index))
            if (const auto found = indexOf.find(zone); found != indexOf.end())
                next[i].push_back(found->second);
    JoinZonesStreamedByRadius(manifest, next);

    const std::vector<bool> flags = ReachableFrom(std::array<size_t, 1>{ indexOf.at(manifest.StartZone) }, next);
    std::unordered_set<ZoneId> reached;
    for (size_t i = 0; i < flags.size(); ++i)
        if (flags[i])
            reached.insert(manifest.Zones[i].Id);
    return reached;
}

} // namespace

std::vector<ContentRiskRecord>
ValidateWorldPartitionManifest(const WorldPartitionManifest& manifest,
                               const WorldPartitionIndex& index)
{
    std::vector<ContentRiskRecord> records;

    // partition.id.duplicate
    {
        std::vector<uint64_t> ids;
        for (const GraphRecord& graph : manifest.Graphs)
            ids.push_back(graph.Id.Value);
        AppendDuplicateIds(records, std::move(ids), ContentRiskSourceKind::Graph, "graph");

        ids = {};
        for (const ZoneHeader& zone : manifest.Zones)
            ids.push_back(zone.Id.Value);
        AppendDuplicateIds(records, std::move(ids), ContentRiskSourceKind::Zone, "zone");

        ids = {};
        for (const TransitionRecord& transition : manifest.Transitions)
            ids.push_back(transition.Id.Value);
        AppendDuplicateIds(records, std::move(ids), ContentRiskSourceKind::Transition, "transition");
    }

    // partition.zone.graph_missing
    {
        std::vector<ContentRiskRecord> rule;
        for (const ZoneHeader& zone : manifest.Zones)
        {
            const bool known = std::any_of(
                manifest.Graphs.begin(), manifest.Graphs.end(),
                [&](const GraphRecord& graph) { return graph.Id == zone.Graph; });
            if (known)
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Error,
                .Kind = ContentRiskSourceKind::Zone,
                .SourceId = zone.Id.Value,
                .RuleId = "partition.zone.graph_missing",
                .Message = std::format("zone {} references missing graph {}",
                                       ZoneDisplayName(manifest, zone.Id),
                                       GraphDisplayName(manifest, zone.Graph)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.graph.streaming_invalid: one record per bad field, so the
    // panel can name each offending value.
    {
        std::vector<ContentRiskRecord> rule;
        for (const GraphRecord& graph : manifest.Graphs)
        {
            const GraphStreamingConfig& streaming = graph.Streaming;
            const auto add = [&](std::string message)
            {
                rule.push_back({
                    .Severity = ContentRiskSeverity::Error,
                    .Kind = ContentRiskSourceKind::Graph,
                    .SourceId = graph.Id.Value,
                    .RuleId = "partition.graph.streaming_invalid",
                    .Message = std::move(message),
                });
            };
            if (streaming.HopCount && *streaming.HopCount < 0)
                add(std::format("graph {} streaming hop count {} is negative",
                                GraphDisplayName(manifest, graph.Id), *streaming.HopCount));
            if (streaming.Radius && (!std::isfinite(*streaming.Radius) || *streaming.Radius < 0.0))
                add(std::format("graph {} streaming radius {} must be finite and non-negative",
                                GraphDisplayName(manifest, graph.Id), *streaming.Radius));
            if (streaming.ResidentZoneCap && *streaming.ResidentZoneCap < 1)
                add(std::format("graph {} streaming resident zone cap {} is below 1",
                                GraphDisplayName(manifest, graph.Id), *streaming.ResidentZoneCap));
            if (streaming.NeighborLogicHops && *streaming.NeighborLogicHops < 0)
                add(std::format("graph {} streaming neighbour logic hops {} is negative",
                                GraphDisplayName(manifest, graph.Id), *streaming.NeighborLogicHops));
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.graph.thinking_beyond_preload: only demanded zones think, so
    // thinking hops past the preload hops change nothing.
    {
        std::vector<ContentRiskRecord> rule;
        for (const GraphRecord& graph : manifest.Graphs)
        {
            const GraphStreamingConfig& streaming = graph.Streaming;
            if (!streaming.HopCount || !streaming.NeighborLogicHops || *streaming.NeighborLogicHops <= *streaming.HopCount)
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Warning,
                .Kind = ContentRiskSourceKind::Graph,
                .SourceId = graph.Id.Value,
                .RuleId = "partition.graph.thinking_beyond_preload",
                .Message = std::format("graph {} thinks {} hops out but preloads only {}; zones past {} are never "
                                       "loaded, so they never think",
                                       GraphDisplayName(manifest, graph.Id), *streaming.NeighborLogicHops,
                                       *streaming.HopCount, *streaming.HopCount),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.transition.endpoint_missing
    {
        std::vector<ContentRiskRecord> rule;
        for (const TransitionRecord& transition : manifest.Transitions)
        {
            if (index.ContainsZone(transition.From) && index.ContainsZone(transition.To))
                continue;
            const ZoneId missing =
                index.ContainsZone(transition.From) ? transition.To : transition.From;
            rule.push_back({
                .Severity = ContentRiskSeverity::Error,
                .Kind = ContentRiskSourceKind::Transition,
                .SourceId = transition.Id.Value,
                .RuleId = "partition.transition.endpoint_missing",
                .Message = std::format("transition {} endpoint {} names no zone",
                                       TransitionLabel(manifest, transition),
                                       Hex(missing.Value)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.transition.self_loop
    {
        std::vector<ContentRiskRecord> rule;
        for (const TransitionRecord& transition : manifest.Transitions)
        {
            if (transition.From != transition.To)
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Error,
                .Kind = ContentRiskSourceKind::Transition,
                .SourceId = transition.Id.Value,
                .RuleId = "partition.transition.self_loop",
                .Message = std::format("transition {} connects zone {} to itself",
                                       TransitionLabel(manifest, transition),
                                       ZoneDisplayName(manifest, transition.From)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.transition.unpaired
    {
        std::vector<ContentRiskRecord> rule;
        for (const TransitionRecord& transition : manifest.Transitions)
        {
            if (transition.Flags.OneWay || transition.Topology == TransitionTopology::Teleport)
                continue;
            const bool paired = std::any_of(
                manifest.Transitions.begin(), manifest.Transitions.end(),
                [&](const TransitionRecord& other)
                { return other.From == transition.To && other.To == transition.From; });
            if (paired)
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Warning,
                .Kind = ContentRiskSourceKind::Transition,
                .SourceId = transition.Id.Value,
                .RuleId = "partition.transition.unpaired",
                .Message = std::format("transition {} ({} to {}) has no reverse edge",
                                       TransitionLabel(manifest, transition),
                                       ZoneDisplayName(manifest, transition.From),
                                       ZoneDisplayName(manifest, transition.To)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.dock.endpoint_invalid
    {
        std::vector<const DockEndpoint*> endpoints;
        for (const ZoneHeader& zone : manifest.Zones)
            for (const DockEndpoint& endpoint : zone.Docks)
                endpoints.push_back(&endpoint);
        std::sort(endpoints.begin(), endpoints.end(), [](const auto* a, const auto* b)
        {
            if (a->Id.Value != b->Id.Value)
                return a->Id.Value < b->Id.Value;
            return a->Side < b->Side;
        });
        for (std::size_t begin = 0; begin < endpoints.size();)
        {
            std::size_t end = begin + 1;
            while (end < endpoints.size() && endpoints[end]->Id == endpoints[begin]->Id)
                ++end;
            const DockEndpoint& first = *endpoints[begin];
            bool valid = first.Id.IsValid() && end - begin == 2;
            if (valid)
            {
                const DockEndpoint& second = *endpoints[begin + 1];
                valid = first.Side != second.Side
                    && first.OwnerZone == second.OtherZone
                    && first.OtherZone == second.OwnerZone
                    && first.Frame.Origin == second.Frame.Origin
                    && first.Frame.HalfExtents == second.Frame.HalfExtents
                    && first.Frame.Normal == -second.Frame.Normal
                    && first.Frame.Right == -second.Frame.Right
                    && first.Frame.Up == second.Frame.Up
                    && first.Directions == second.Directions;
            }
            for (std::size_t i = begin; i < end && valid; ++i)
            {
                const DockEndpoint& endpoint = *endpoints[i];
                const ZoneHeader* owner = nullptr;
                const ZoneHeader* other = nullptr;
                for (const ZoneHeader& zone : manifest.Zones)
                {
                    if (zone.Id == endpoint.OwnerZone)
                        owner = &zone;
                    if (zone.Id == endpoint.OtherZone)
                        other = &zone;
                }
                valid = owner != nullptr && other != nullptr && owner != other
                    && IsValidApertureFrame(endpoint.Frame)
                    && endpoint.Directions >= 1u && endpoint.Directions <= 3u;
            }
            if (!valid)
            {
                records.push_back({
                    .Severity = ContentRiskSeverity::Error,
                    .Kind = ContentRiskSourceKind::Dock,
                    .SourceId = first.Id.Value,
                    .RuleId = "partition.dock.endpoint_invalid",
                    .Message = std::format("dock {} does not have two valid reciprocal endpoints",
                                           Hex(first.Id.Value)),
                });
            }
            begin = end;
        }
    }

    // partition.link.endpoint_invalid
    {
        std::vector<const LinkEndpoint*> endpoints;
        for (const ZoneHeader& zone : manifest.Zones)
            for (const LinkEndpoint& endpoint : zone.Links)
                endpoints.push_back(&endpoint);
        std::sort(endpoints.begin(), endpoints.end(), [](const auto* a, const auto* b)
        {
            if (a->Id.Value != b->Id.Value)
                return a->Id.Value < b->Id.Value;
            return a->Side < b->Side;
        });
        for (std::size_t begin = 0; begin < endpoints.size();)
        {
            std::size_t end = begin + 1;
            while (end < endpoints.size() && endpoints[end]->Id == endpoints[begin]->Id)
                ++end;
            const LinkEndpoint& first = *endpoints[begin];
            bool valid = first.Id.IsValid() && end - begin == 2 && first.Kind == 0;
            if (valid)
            {
                const LinkEndpoint& second = *endpoints[begin + 1];
                valid = first.Side != second.Side && first.Kind == second.Kind
                    && first.OwnerZone == second.OtherZone
                    && first.OtherZone == second.OwnerZone
                    && first.Directions >= 1u && first.Directions <= 3u
                    && first.Aperture.has_value() == second.Aperture.has_value();
                for (const LinkEndpoint* endpoint : { &first, &second })
                    if (valid && endpoint->Aperture.has_value())
                        valid = IsValidApertureFrame(*endpoint->Aperture);
            }
            if (!valid)
            {
                records.push_back({
                    .Severity = ContentRiskSeverity::Error,
                    .Kind = ContentRiskSourceKind::Link,
                    .SourceId = first.Id.Value,
                    .RuleId = "partition.link.endpoint_invalid",
                    .Message = std::format("link {} does not have two valid reciprocal endpoints",
                                           Hex(first.Id.Value)),
                });
            }
            begin = end;
        }
    }

    // partition.zone.scene_missing
    {
        std::vector<ContentRiskRecord> rule;
        for (const ZoneHeader& zone : manifest.Zones)
        {
            if (!zone.SceneRef.empty())
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Error,
                .Kind = ContentRiskSourceKind::Zone,
                .SourceId = zone.Id.Value,
                .RuleId = "partition.zone.scene_missing",
                .Message = std::format("zone {} has no scene reference",
                                       ZoneDisplayName(manifest, zone.Id)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.zone.bounds_invalid
    {
        std::vector<ContentRiskRecord> rule;
        for (const ZoneHeader& zone : manifest.Zones)
        {
            if (IsFinitePositiveAabb(zone.Bounds))
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Error,
                .Kind = ContentRiskSourceKind::Zone,
                .SourceId = zone.Id.Value,
                .RuleId = "partition.zone.bounds_invalid",
                .Message = std::format("zone {} bounds are invalid",
                                       ZoneDisplayName(manifest, zone.Id)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }

    // partition.graph.unreachable, suppressed entirely when no_start_zone fires.
    const bool startZoneKnown =
        manifest.StartZone.IsValid() && index.ContainsZone(manifest.StartZone);
    if (startZoneKnown)
    {
        const std::unordered_set<ZoneId> reached = ZonesReachedFromStart(manifest, index);
        std::vector<ContentRiskRecord> rule;
        for (const ZoneHeader& zone : manifest.Zones)
        {
            if (reached.contains(zone.Id))
                continue;
            rule.push_back({
                .Severity = ContentRiskSeverity::Warning,
                .Kind = ContentRiskSourceKind::Zone,
                .SourceId = zone.Id.Value,
                .RuleId = "partition.graph.unreachable",
                .Message = std::format("zone {} is not reachable from the start zone",
                                       ZoneDisplayName(manifest, zone.Id)),
            });
        }
        AppendSortedBySourceId(records, std::move(rule));
    }
    else
    {
        records.push_back({
            .Severity = ContentRiskSeverity::Warning,
            .Kind = ContentRiskSourceKind::World,
            .SourceId = 0,
            .RuleId = "partition.world.no_start_zone",
            .Message = "world start zone is not designated or names no zone",
        });
    }

    return records;
}
