#include <spatial/acoustic/ZoneAcoustics.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/RuntimeWorld.h>

namespace
{
// Among a zone's resources, so what it put in the store leaves with the zone.
class AcousticZoneLease
{
public:
    AcousticZoneLease(AcousticZones& zones, ZoneId zone, LoadedAcousticZone loaded)
        : Zones(zones)
        , Zone(zone)
    {
        Zones.Put(Zone, std::move(loaded));
    }
    ~AcousticZoneLease() { Zones.Remove(Zone); }

    AcousticZoneLease(const AcousticZoneLease&) = delete;
    AcousticZoneLease& operator=(const AcousticZoneLease&) = delete;

private:
    AcousticZones& Zones;
    ZoneId Zone;
};
} // namespace

const LoadedAcousticZone* AcousticZones::Find(ZoneId zone) const
{
    const auto found = Zones.find(zone);
    return found != Zones.end() ? &found->second : nullptr;
}

void AttachZoneAcoustics(RuntimeWorld& runtime, RuntimeZoneRecord& zone, AcousticZoneFile file)
{
    World& world = runtime.Entities();
    AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones == nullptr)
        zones = &world.AddResource<AcousticZones>();
    LoadedAcousticZone loaded{ std::move(file.Zone),
                               FindTags(world.TryGetResource<GameplayTagRegistry>(), file.SurfaceNames) };
    zone.Resources.Add<AcousticZoneLease>(*zones, zone.Id, std::move(loaded));
}
