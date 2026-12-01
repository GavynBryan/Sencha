#include <zone/DockRoute.h>

#include <zone/WorldPartitionIndex.h>
#include <zone/ZoneDemand.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace
{
    const ZoneHeader* FindHeader(const WorldPartitionManifest& manifest, ZoneId zone)
    {
        const auto found = std::ranges::find(manifest.Zones, zone, &ZoneHeader::Id);
        return found != manifest.Zones.end() ? &*found : nullptr;
    }
}

const DockEndpoint* FirstDockToward(const WorldPartitionManifest& manifest, const WorldPartitionIndex& index,
                                    ZoneId from, ZoneId to)
{
    const ZoneHeader* start = FindHeader(manifest, from);
    if (from == to || start == nullptr || FindHeader(manifest, to) == nullptr)
        return nullptr;
    struct Reached
    {
        ZoneId Zone;
        GraphId Graph;
        const DockEndpoint* First = nullptr;
    };
    std::vector<Reached> reached{ { from, start->Graph, nullptr } };
    for (std::size_t next = 0; next < reached.size(); ++next)
    {
        const Reached at = reached[next];
        for (const DockEndpoint& dock : index.DocksFrom(at.Zone))
        {
            const ZoneHeader* beyond = FindHeader(manifest, dock.OtherZone);
            if (beyond == nullptr || !EndpointAllowsOutgoing(dock.Side, dock.Directions)
                || !ZoneGraphMayExpand(start->Graph, at.Graph, beyond->Graph)
                || std::ranges::any_of(reached, [&](const Reached& r) { return r.Zone == dock.OtherZone; }))
                continue;
            const DockEndpoint* first = at.First != nullptr ? at.First : &dock;
            if (dock.OtherZone == to)
                return first;
            reached.push_back({ dock.OtherZone, beyond->Graph, first });
        }
    }
    return nullptr;
}
