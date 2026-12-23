#include <spatial/acoustic/ZoneAcoustics.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionManifest.h>

#include <atomic>
#include <utility>

namespace
{
// Among a zone's resources, so what it put in the store leaves with the zone.
class AcousticZoneLease
{
public:
    AcousticZoneLease(AcousticZones& zones, ZoneId zone, LoadedAcousticZone loaded,
                      std::span<const DockEndpoint> docks)
        : Zones(zones)
        , Zone(zone)
    {
        Zones.Put(Zone, std::move(loaded), docks);
    }
    ~AcousticZoneLease() { Zones.Remove(Zone); }

    AcousticZoneLease(const AcousticZoneLease&) = delete;
    AcousticZoneLease& operator=(const AcousticZoneLease&) = delete;

private:
    AcousticZones& Zones;
    ZoneId Zone;
};
} // namespace

std::uint64_t AcousticZones::NextVersion()
{
    static std::atomic<std::uint64_t> last{ 0 };
    return ++last;
}

const LoadedAcousticZone* AcousticZones::Find(ZoneId zone) const
{
    const auto found = Zones.find(zone);
    return found != Zones.end() ? &found->second : nullptr;
}

void AcousticZones::Put(ZoneId zone, LoadedAcousticZone loaded, std::span<const DockEndpoint> docks)
{
    Remove(zone);
    LoadedAcousticZone& here = Zones.emplace(zone, std::move(loaded)).first->second;
    here.Ways = WaysWithin(zone, here.Zone);
    for (const DockEndpoint& dock : docks)
        if (const auto there = Zones.find(dock.OtherZone); there != Zones.end() && dock.OtherZone != zone)
            JoinAcrossDock(dock.Frame, { zone, here.Zone, here.Joins },
                           { dock.OtherZone, there->second.Zone, there->second.Joins }, NextOpening);
}

void AcousticZones::Remove(ZoneId zone)
{
    Current = NextVersion();
    Zones.erase(zone);
    for (auto& [id, other] : Zones)
        std::erase_if(other.Joins, [zone](const AcousticWay& way) { return way.ToZone == zone; });
}

void AttachZoneAcoustics(RuntimeWorld& runtime, RuntimeZoneRecord& zone, AcousticZoneFile file,
                         std::span<const DockEndpoint> docks)
{
    World& world = runtime.Entities();
    AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones == nullptr)
        zones = &world.AddResource<AcousticZones>();
    LoadedAcousticZone loaded{ .Zone = std::move(file.Zone),
                               .SurfaceTags =
                                   FindTags(world.TryGetResource<GameplayTagRegistry>(), file.SurfaceNames),
                               .Ways = {},
                               .Joins = {} };
    zone.Resources.Add<AcousticZoneLease>(*zones, zone.Id, std::move(loaded), docks);
}
