#pragma once

#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <spatial/acoustic/AcousticVolumes.h>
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

// The two apertures of a world link, their normals pointing out of their fronts.
struct AcousticLink
{
    ZoneId ZoneA;
    ZoneId ZoneB;
    ApertureFrame FrameA;
    ApertureFrame FrameB;

    friend bool operator==(const AcousticLink&, const AcousticLink&) = default;
};

// A rectangle something stands in, so that sound is quieter through it.
struct BlockedRectangle
{
    ZoneId Zone;
    std::uint32_t From = kNoAcousticNode;
    ZoneId ToZone; // another where it joins two
    std::uint32_t To = kNoAcousticNode;
    std::uint32_t Rectangle = 0;
    ApertureFrame Frame; // its normal from From to To
    float Along = 0.0f;  // metres past Frame's plane where the blocker stands
    AcousticLoss Loss;
    EntityId Blocker; // what covers most of it: one door can stand in several, where zones overlap
    float DecibelsWalked = 0.0f; // when BlockingVersion last changed for it

    // Whether `position` is in the doorway or within a metre of it, where the blocker's plane and not the
    // wall's says which side it is on.
    [[nodiscard]] bool IsBeside(const Vec3d& position) const;
    // Whether it is on From's side of the blocker.
    [[nodiscard]] bool IsBefore(const Vec3d& position) const;
    // Whether a straight line from one to the other has to go through the blocker.
    [[nodiscard]] bool StandsBetween(const Vec3d& a, const Vec3d& b) const;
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
    // Joins the zones that are here through these world links, and no longer through any others. To be called again
    // after a Put. A link that is joined and stays costs nothing more.
    void JoinLinks(std::span<const AcousticLink> links);
    [[nodiscard]] bool HasLinks() const { return !Links.empty(); }

    // To the nearest aperture of those links. Infinite with none.
    [[nodiscard]] float MetresToLink(const Vec3d& position) const;

    // Has `blocker`, standing `along` metres past the plane of `way`, one of the zone's own, take `loss` from
    // sound through it both ways. No loss clears it.
    void Block(ZoneId zone, const AcousticWay& way, const AcousticLoss& loss, EntityId blocker, float along = 0.0f);
    [[nodiscard]] std::span<const BlockedRectangle> BlockedRectangles() const { return CurrentlyBlocked; }
    // Another number once an opening is blocked so much more or less that the best way round may be another.
    [[nodiscard]] std::uint64_t BlockingVersion() const { return CurrentBlocking; }

    // Where a designer overrules the zones, in any of them or none.
    AcousticVolumes Volumes;

private:
    // Its ways are those with an Opening from First up to End.
    struct JoinedLink
    {
        AcousticLink Link;
        std::uint32_t First = 0;
        std::uint32_t End = 0;
    };

    [[nodiscard]] static std::uint64_t NextVersion();
    void Unjoin(const JoinedLink& joined);
    // False when one of its zones is not here.
    bool Join(const AcousticLink& link);
    // Of the way out of the node through that rectangle.
    void SetLoss(ZoneId zone, std::uint32_t node, std::uint32_t rectangle, const AcousticLoss& loss);

    std::map<ZoneId, LoadedAcousticZone> Zones;
    std::vector<JoinedLink> Links;
    std::uint64_t Current = NextVersion();
    std::uint64_t CurrentBlocking = NextVersion();
    std::vector<BlockedRectangle> CurrentlyBlocked;
    std::uint32_t NextRectangle = 0;
    std::uint32_t NextOpening = kFirstJoinedOpening;
};

// Puts the zone's acoustics in the World's AcousticZones until the zone's record goes: at its
// detach, when its import is refused, or with the world. Owner thread, while it is attaching.
void AttachZoneAcoustics(RuntimeWorld& runtime, RuntimeZoneRecord& zone, AcousticZoneFile file,
                         std::span<const DockEndpoint> docks);
