#include <zone/ZoneRules.h>

#include <ecs/World.h>
#include <zone/CrossesZones.h>

ZoneRules& EnsureZoneRules(World& world)
{
    if (ZoneRules* rules = world.TryGetResource<ZoneRules>())
        return *rules;
    return world.AddResource<ZoneRules>();
}

bool ClassifyZoneCrossings(const World& world, const ZoneRules& rules, const ZoneCrossingChunk& chunk,
                           std::span<ZoneCrossingRow> rows)
{
    std::fill(rows.begin(), rows.end(), ZoneCrossingRow{});
    for (const ZoneCrossingClassifyFn classify : rules.Crossing.Ordered())
        classify(chunk, rows);

    const bool tagged = chunk.Count() > 0 && MayCrossZones(world, chunk.Entity(0));
    bool any = false;
    for (ZoneCrossingRow& row : rows)
    {
        if (tagged && row.Rule != ZoneCrossingRule::Never)
            row.Rule = ZoneCrossingRule::Crosses;
        any = any || row.Rule == ZoneCrossingRule::Crosses || row.Rule == ZoneCrossingRule::HomeBound;
    }
    return any;
}
