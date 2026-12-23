#include <spatial/acoustic/ZoneAcoustics.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ranges>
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
    std::erase_if(Links, [zone](const JoinedLink& joined)
                  { return joined.Link.ZoneA == zone || joined.Link.ZoneB == zone; });
    std::erase_if(CurrentlyBlocked, [zone](const BlockedRectangle& blocked) { return blocked.Zone == zone || blocked.ToZone == zone; });
}

void AcousticZones::JoinLinks(std::span<const AcousticLink> links)
{
    const auto isGone = [links](const JoinedLink& joined)
    { return std::ranges::find(links, joined.Link) == links.end(); };
    for (const JoinedLink& joined : Links | std::views::filter(isGone))
        Unjoin(joined);
    bool hasChanged = std::erase_if(Links, isGone) > 0;
    for (const AcousticLink& link : links)
        if (std::ranges::find(Links, link, &JoinedLink::Link) == Links.end())
            hasChanged |= Join(link);
    if (hasChanged)
        Current = NextVersion();
}

void AcousticZones::Unjoin(const JoinedLink& joined)
{
    const auto isOfLink = [&joined](const AcousticWay& way)
    { return way.Opening >= joined.First && way.Opening < joined.End; };
    std::erase_if(Zones.at(joined.Link.ZoneA).Joins, isOfLink);
    std::erase_if(Zones.at(joined.Link.ZoneB).Joins, isOfLink);
}

bool AcousticZones::Join(const AcousticLink& link)
{
    const auto a = Zones.find(link.ZoneA);
    const auto b = Zones.find(link.ZoneB);
    if (a == Zones.end() || b == Zones.end())
        return false;
    const std::uint32_t first = NextOpening;
    JoinAcrossLink(link.FrameA, link.FrameB, { link.ZoneA, a->second.Zone, a->second.Joins },
                   { link.ZoneB, b->second.Zone, b->second.Joins }, NextOpening);
    Links.push_back({ link, first, NextOpening });
    return true;
}

float AcousticZones::MetresToLink(const Vec3d& position) const
{
    float least = std::numeric_limits<float>::infinity();
    for (const JoinedLink& joined : Links)
        for (const ApertureFrame* end : { &joined.Link.FrameA, &joined.Link.FrameB })
            least = std::min(least, Vec3d::Distance(NearestPointInAperture(*end, position), position));
    return least;
}

bool BlockedRectangle::IsBeside(const Vec3d& position) const
{
    constexpr float kPastDoorway = 1.0f;
    return PointWithinApertureDepth(Frame, position, std::abs(Along) + kPastDoorway);
}

bool BlockedRectangle::IsBefore(const Vec3d& position) const
{
    return ApertureSignedDistance(Frame, position) < (IsBeside(position) ? Along : 0.0f);
}

bool BlockedRectangle::StandsBetween(const Vec3d& a, const Vec3d& b) const
{
    if (IsBefore(a) == IsBefore(b))
        return false;
    ApertureFrame blocker = Frame;
    blocker.Origin += Frame.Normal * Along;
    // Past the edge of a blocker that hangs off the wall, a line still comes out of the doorway behind it.
    return CrossAperture(blocker, a, b).has_value() || CrossAperture(Frame, a, b).has_value();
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
    blocked->Along = along;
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
