#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <spatial/acoustic/AcousticWay.h>
#include <spatial/acoustic/AcousticZone.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

struct DockEndpoint;
class RuntimeWorld;
struct RuntimeZoneRecord;

struct LoadedAcousticZone
{
    AcousticZone Zone;
    // What Zone.SurfaceMaterials picks from; one the game does not declare is no tag.
    std::vector<GameplayTagId> SurfaceTags;
    AcousticWays Ways;   // through its own openings
    AcousticWays Joins;  // into the zones it docks with that are attached too
};

// A resource of the World: the acoustics of every zone attached now that was cooked with some.
class AcousticZones
{
public:
    AcousticZones() = default;
    AcousticZones(const AcousticZones&) = delete;
    AcousticZones& operator=(const AcousticZones&) = delete;

    // Good until that zone is detached.
    [[nodiscard]] const LoadedAcousticZone* Find(ZoneId zone) const;
    [[nodiscard]] std::size_t Count() const { return Zones.size(); }
    [[nodiscard]] const std::map<ZoneId, LoadedAcousticZone>& All() const { return Zones; }
    // Another number after every change, and never one that another AcousticZones has had.
    [[nodiscard]] std::uint64_t Version() const { return Current; }

    // `docks` are the zone's own; it is joined to the zones across them that are here.
    void Put(ZoneId zone, LoadedAcousticZone loaded, std::span<const DockEndpoint> docks);
    void Remove(ZoneId zone);

private:
    [[nodiscard]] static std::uint64_t NextVersion();

    std::map<ZoneId, LoadedAcousticZone> Zones;
    std::uint64_t Current = NextVersion();
    std::uint32_t NextOpening = kFirstJoinedOpening;
};

// Puts the zone's acoustics in the World's AcousticZones until the zone's record goes: at its
// detach, when its import is refused, or with the world. Owner thread, while it is attaching.
void AttachZoneAcoustics(RuntimeWorld& runtime, RuntimeZoneRecord& zone, AcousticZoneFile file,
                         std::span<const DockEndpoint> docks);
