#include <zone/ZoneCrossingRules.h>

#include <ecs/World.h>
#include <zone/CrossesZones.h>

void ZoneCrossingRules::Register(ZoneCrossingClassifyFn classify)
{
    if (std::find(Classifiers.begin(), Classifiers.end(), classify) == Classifiers.end())
        Classifiers.push_back(classify);
}

bool ZoneCrossingRules::Classify(const World& world, const ZoneCrossingChunk& chunk,
                                 std::span<ZoneCrossingRow> rows) const
{
    std::fill(rows.begin(), rows.end(), ZoneCrossingRow{});
    for (const ZoneCrossingClassifyFn classify : Classifiers)
        classify(chunk, rows);

    const bool tagged = world.IsRegistered<CrossesZones>() && chunk.Count() > 0
                        && world.HasComponent<CrossesZones>(chunk.Entity(0));
    bool any = false;
    for (ZoneCrossingRow& row : rows)
    {
        if (tagged && row.Rule != ZoneCrossingRule::Never)
            row.Rule = ZoneCrossingRule::Crosses;
        any = any || row.Rule == ZoneCrossingRule::Crosses || row.Rule == ZoneCrossingRule::HomeBound;
    }
    return any;
}

void InstallZoneCrossingRule(World& world, ZoneCrossingClassifyFn classify)
{
    ZoneCrossingRules& rules = world.HasResource<ZoneCrossingRules>() ? world.GetResource<ZoneCrossingRules>()
                                                                      : world.AddResource<ZoneCrossingRules>();
    rules.Register(classify);
}
