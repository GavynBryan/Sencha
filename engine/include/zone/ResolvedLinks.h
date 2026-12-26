#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneId.h>
#include <zone/ZoneParticipation.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class RuntimeWorld;
class World;

// One link while both of its apertures are resident and valid: every consumer
// of a link reads this record and rebuilds none of it.
struct ResolvedLink
{
    LinkId Id{};
    EntityId Link{};
    EntityId ApertureA{};
    EntityId ApertureB{};
    ZoneId ZoneA{};
    ZoneId ZoneB{};
    ApertureFrame FrameA{};
    ApertureFrame FrameB{};
    Transform3f AToB{};
    Transform3f BToA{};
    std::uint32_t Directions = DockDirectionBoth;
    bool Upright = false;
    bool CarriesLiveLight = false;
    float ExitRise = ExitRiseOf(WorldLink{});
    LinkGravity Gravity = LinkGravity::Preserved;
    StoragePartitionId PartitionA{};
    StoragePartitionId PartitionB{};
    // Each zone's participation as of the last update: the frame's.
    ZoneParticipation ParticipationA{};
    ZoneParticipation ParticipationB{};
};

// The resident, valid end of a link whose other zone is not resident: what a
// traveller meets there is a door that does not open yet.
struct WaitingLinkEnd
{
    LinkId Id{};
    DockSide Side = DockSide::A;
    ZoneId Zone{};
    ApertureFrame Frame{};
    ZoneParticipation Participation{};
};

// One aperture of a link as a traveller meets it: an end of an active link, or
// the resident end of a link still waiting on its other zone (Link is null).
struct ResolvedLinkEnd
{
    LinkId Id{};
    DockSide Side = DockSide::A;
    const ApertureFrame* Frame = nullptr;
    ZoneParticipation Participation{};
    const ResolvedLink* Link = nullptr;
};

enum class LinkResolution : std::uint8_t
{
    // Only in a transition: the link was not, or is no longer, authored.
    Absent,
    DemandOnly,
    AwaitingA,
    AwaitingB,
    AwaitingBoth,
    Active,
    Invalid,
};

enum class LinkFault : std::uint8_t
{
    None,
    OneEndpoint,
    SameAperture,
    ClaimedTwice,
    NotAnAperture,
    ZoneMismatch,
    InvalidFrame,
    ExtentsDiffer,
    Moved,
    NoId,
    SharedId,
};

[[nodiscard]] const char* LinkResolutionName(LinkResolution resolution);
[[nodiscard]] const char* LinkFaultName(LinkFault fault);

struct LinkState
{
    LinkId Id{};
    EntityId Link{};
    ZoneId ZoneA{};
    ZoneId ZoneB{};
    LinkResolution Resolution = LinkResolution::DemandOnly;
    LinkFault Fault = LinkFault::None;
};

struct LinkTransition
{
    LinkId Id{};
    LinkResolution From = LinkResolution::Absent;
    LinkResolution To = LinkResolution::Absent;
    LinkFault Fault = LinkFault::None;
};

struct ResolvedLinksStats
{
    std::uint32_t Active = 0;
    std::uint32_t Awaiting = 0;
    std::uint32_t Invalid = 0;
    std::uint32_t DemandOnly = 0;
    // Rebuilds in the last update, which is zero or one, and since creation.
    std::uint32_t Rebuilds = 0;
    std::uint64_t TotalRebuilds = 0;
};

// World resource holding every authored link's resolution and the records of
// the active ones, in link id order. Updated once a frame on the frame thread,
// so the span is the same for every fixed tick and render extraction of that
// frame. docs/zone/links.md, "Resolution".
class ResolvedLinks
{
public:
    ResolvedLinks();
    ~ResolvedLinks();
    ResolvedLinks(const ResolvedLinks&) = delete;
    ResolvedLinks& operator=(const ResolvedLinks&) = delete;

    [[nodiscard]] std::span<const ResolvedLink> Active() const { return Active_; }
    // Links awaiting one zone whose other end resolved, in link id order.
    [[nodiscard]] std::span<const WaitingLinkEnd> Waiting() const { return Waiting_; }
    [[nodiscard]] std::span<const LinkState> States() const { return States_; }
    // What changed state in the last update; each change is listed once.
    [[nodiscard]] std::span<const LinkTransition> Transitions() const { return Transitions_; }
    [[nodiscard]] const ResolvedLinksStats& Stats() const { return Stats_; }
    [[nodiscard]] const ResolvedLink* Find(LinkId id) const;
    [[nodiscard]] const WaitingLinkEnd* FindWaiting(LinkId id) const;
    // One end of a link that is active, or waiting with that end resident.
    [[nodiscard]] std::optional<ResolvedLinkEnd> FindEnd(LinkId id, DockSide side) const;
    // The frame of the end FindEnd finds.
    [[nodiscard]] const ApertureFrame* FrameOf(LinkId id, DockSide side) const;

    // Rebuilds only when a link, an aperture, an aperture's transform, a
    // resolved entity's life or a named zone's residency may have changed.
    void Update(RuntimeWorld& runtime);

private:
    struct Cache;

    void Rebuild(RuntimeWorld& runtime);
    void RefreshParticipation(const RuntimeWorld& runtime);
    [[nodiscard]] bool NeedsRebuild(const RuntimeWorld& runtime);

    std::vector<ResolvedLink> Active_;
    std::vector<WaitingLinkEnd> Waiting_;
    std::vector<LinkState> States_;
    std::vector<LinkTransition> Transitions_;
    ResolvedLinksStats Stats_;
    std::unique_ptr<Cache> Cache_;
};

[[nodiscard]] ResolvedLinkEnd EndOf(const ResolvedLink& link, DockSide side);

// What entering `link` at `entered` leads to.
[[nodiscard]] const Transform3f& MappingFrom(const ResolvedLink& link, DockSide entered);
// Whether the far zone is in the Physics set: past this end, only then does anything meet what crosses.
[[nodiscard]] bool ExitInPhysics(const ResolvedLink& link, DockSide entered);
[[nodiscard]] const ZoneParticipation& ExitParticipation(const ResolvedLink& link, DockSide entered);
// Whether an eye looking into the end at `entered` sees where a traveller would go:
// the link lets one in that way and the far zone is drawn.
[[nodiscard]] bool ShowsWayThrough(const ResolvedLink& link, DockSide entered);
[[nodiscard]] StoragePartitionId ExitPartition(const ResolvedLink& link, DockSide entered);
[[nodiscard]] ZoneId ExitZone(const ResolvedLink& link, DockSide entered);

// The World's active links; none when it resolves no links.
[[nodiscard]] std::span<const ResolvedLink> ActiveLinksOf(const World& world);
[[nodiscard]] ResolvedLinkEnd EndOf(const WaitingLinkEnd& end);

// Every end of the active and waiting links, in link id order, side A first.
template <typename Visit>
void ForEachLinkEnd(std::span<const ResolvedLink> active, std::span<const WaitingLinkEnd> waiting, Visit&& visit)
{
    std::size_t a = 0;
    std::size_t w = 0;
    while (a < active.size() || w < waiting.size())
    {
        if (w == waiting.size() || (a < active.size() && active[a].Id.Value <= waiting[w].Id.Value))
        {
            visit(EndOf(active[a], DockSide::A));
            visit(EndOf(active[a], DockSide::B));
            ++a;
        }
        else
            visit(EndOf(waiting[w++]));
    }
}

struct LinkEndCrossing
{
    ResolvedLinkEnd End{};
    ApertureCrossing Crossing{};
};

// The earliest front-to-back crossing of an accepted end's rectangle, widened by
// `edgeTolerance`. A tie goes to the lower link id, then side A. The one crossing
// search every consumer of the resolved links shares.
template <typename Accept>
[[nodiscard]] std::optional<LinkEndCrossing> FirstApertureCrossing(std::span<const ResolvedLink> active,
                                                                   std::span<const WaitingLinkEnd> waiting,
                                                                   const Vec3d& from, const Vec3d& to,
                                                                   float edgeTolerance, Accept&& accept)
{
    std::optional<LinkEndCrossing> first;
    ForEachLinkEnd(active, waiting, [&](const ResolvedLinkEnd& end) {
        if (!accept(end))
            return;
        const std::optional<ApertureCrossing> crossing = CrossApertureFromFront(*end.Frame, from, to, edgeTolerance);
        if (!crossing)
            return;
        // Ends arrive in tie order, so only a strictly earlier crossing replaces the one held.
        if (!first || crossing->Fraction < first->Crossing.Fraction)
            first = LinkEndCrossing{ end, *crossing };
    });
    return first;
}

// The first aperture, active or waiting, a segment from the exit of `link`
// entered at `entered` reaches, that exit aside: where a one-hop traversal
// stops for the tick, to cross it on the next.
[[nodiscard]] std::optional<LinkEndCrossing> NextApertureAfterExit(const ResolvedLinks& links, LinkId link,
                                                                   DockSide entered, const Vec3d& from,
                                                                   const Vec3d& to);

struct LinkContinuation
{
    const ResolvedLink* Link = nullptr;
    // The aperture the segment entered through the front of.
    DockSide Entered = DockSide::A;
    ApertureCrossing Crossing{};
    // The entered side's mapping.
    Transform3f Mapping{};
    // The rest of the segment, carried through the mapping: from where it
    // leaves the other aperture to where its end lands.
    Vec3d Exit = Vec3d::Zero();
    Vec3d End = Vec3d::Zero();
};

// Which apertures a continuation enters: a traveller only where its link's
// Directions let one in and the far zone takes part in physics, so what it
// meets there exists; something only seen, a particle, where they let one in
// and the far zone is drawn (ShowsWayThrough); a line of sight either,
// wherever it leads.
enum class LinkEntry : std::uint8_t
{
    Travel,
    Shown,
    Sight,
};

[[nodiscard]] bool Enters(LinkEntry entry, const ResolvedLink& link, DockSide entered);

// The rest of a segment that ends at `to`, past the end of an active link it crosses.
[[nodiscard]] LinkContinuation ContinuationPast(const LinkEndCrossing& crossing, const Vec3d& to);

// The first aperture a segment passes through from the front, that `entry`
// may enter, and the remainder of the segment carried through. Earliest
// crossing first; a tie goes to the lower link id, then side A. One hop: the
// remainder is not tested again.
[[nodiscard]] std::optional<LinkContinuation> ContinueThroughLinks(
    std::span<const ResolvedLink> links, const Vec3d& from, const Vec3d& to, LinkEntry entry = LinkEntry::Travel,
    float edgeTolerance = ApertureTolerance::RectangleEdge);
