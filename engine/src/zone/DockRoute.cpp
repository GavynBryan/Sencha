#include <zone/DockRoute.h>

#include <zone/WorldPartitionIndex.h>

#include <algorithm>
#include <cstddef>
#include <vector>

const DockEndpoint* FirstDockToward(const WorldPartitionIndex& index, ZoneId from, ZoneId to)
{
    if (from == to || !index.ContainsZone(from) || !index.ContainsZone(to))
        return nullptr;
    struct Reached
    {
        ZoneId Zone;
        const DockEndpoint* First = nullptr;
    };
    std::vector<Reached> reached{ { from, nullptr } };
    for (std::size_t next = 0; next < reached.size(); ++next)
    {
        const Reached at = reached[next];
        for (const DockEndpoint& dock : index.DocksFrom(at.Zone))
        {
            if (!EndpointAllowsOutgoing(dock.Side, dock.Directions)
                || std::ranges::any_of(reached, [&](const Reached& r) { return r.Zone == dock.OtherZone; }))
                continue;
            const DockEndpoint* first = at.First != nullptr ? at.First : &dock;
            if (dock.OtherZone == to)
                return first;
            reached.push_back({ dock.OtherZone, first });
        }
    }
    return nullptr;
}
