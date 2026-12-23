#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <spatial/acoustic/AcousticZone.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

class RuntimeWorld;
struct RuntimeZoneRecord;

struct LoadedAcousticZone
{
    AcousticZone Zone;
    // What Zone.SurfaceMaterials picks from; one the game does not declare is no tag.
    std::vector<GameplayTagId> SurfaceTags;
};

// A resource of the World: the acoustics of every zone attached now that was cooked with some.
class AcousticZones
{
public:
    // Good until that zone is detached.
    [[nodiscard]] const LoadedAcousticZone* Find(ZoneId zone) const;
    [[nodiscard]] std::size_t Count() const { return Zones.size(); }

    void Put(ZoneId zone, LoadedAcousticZone loaded) { Zones.insert_or_assign(zone, std::move(loaded)); }
    void Remove(ZoneId zone) { Zones.erase(zone); }

private:
    std::unordered_map<ZoneId, LoadedAcousticZone> Zones;
};

// Puts the zone's acoustics in the World's AcousticZones until the zone's record goes: at its
// detach, when its import is refused, or with the world. Owner thread, while it is attaching.
void AttachZoneAcoustics(RuntimeWorld& runtime, RuntimeZoneRecord& zone, AcousticZoneFile file);
