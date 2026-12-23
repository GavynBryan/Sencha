#include <spatial/acoustic/ZoneAcoustics.h>

#include <spatial/acoustic/BlockerMeasure.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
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
    here.Ways = WaysWithin(zone, here.Zone, NextRectangle);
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
    std::erase_if(CurrentlyBlocked, [zone](const BlockedRectangle& blocked) { return blocked.Zone == zone || blocked.ToZone == zone; });
}

void AcousticZones::Block(ZoneId zone, const AcousticWay& way, const AcousticLoss& loss, EntityId blocker,
                          float along)
{
    // Less than this changes how loud a way round is, and not which one is best.
    constexpr float kWorthWalkingAgain = 3.0f;

    auto blocked = std::ranges::find(CurrentlyBlocked, way.Rectangle, &BlockedRectangle::Rectangle);
    if (blocked == CurrentlyBlocked.end())
        blocked = CurrentlyBlocked.insert(blocked, { .Zone = zone,
                                                     .From = way.From,
                                                     .ToZone = way.ToZone,
                                                     .To = way.To,
                                                     .Rectangle = way.Rectangle,
                                                     .Frame = way.Frame,
                                                     .Loss = {},
                                                     .Blocker = {} });
    blocked->Loss = loss;
    blocked->Blocker = blocker;
    // No farther than the wall goes, so that nothing gets from room to room without crossing it. A way with no wall
    // of its own is part way along a passage or on a dock, where the passage goes on.
    const float farthest = way.Depth > 0.0f ? way.Depth * 0.5f : kBlockerReach;
    blocked->Frame.Origin = way.Frame.Origin + way.Frame.Normal * std::clamp(along, -farthest, farthest);
    if (std::abs(loss.Decibels - blocked->DecibelsWalked) >= kWorthWalkingAgain)
    {
        blocked->DecibelsWalked = loss.Decibels;
        CurrentBlocking = NextVersion();
    }
    SetLoss(zone, way.From, way.Rectangle, loss);
    SetLoss(way.ToZone, way.To, way.Rectangle, loss);
    if (loss == AcousticLoss{})
        CurrentlyBlocked.erase(blocked);
}

void AcousticZones::SetLoss(ZoneId zone, std::uint32_t node, std::uint32_t rectangle, const AcousticLoss& loss)
{
    LoadedAcousticZone& loaded = Zones.at(zone);
    for (AcousticWays* ways : { &loaded.Ways, &loaded.Joins })
        for (AcousticWay& way : std::ranges::equal_range(*ways, node, {}, &AcousticWay::From))
            if (way.Rectangle == rectangle)
                way.BlockedLoss = loss;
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
