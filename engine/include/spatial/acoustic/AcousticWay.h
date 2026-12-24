#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <spatial/acoustic/AcousticLoss.h>
#include <spatial/acoustic/AcousticZone.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// An opening as sound meets it from one side: a way out of one node into another, of the same zone
// or, at a dock or a world link, of another.
struct AcousticWay
{
    std::uint32_t From = kNoAcousticNode;
    ZoneId ToZone;
    std::uint32_t To = kNoAcousticNode;
    // The same for every way through one opening, in either direction. Two zones use the same numbers for
    // their own, so only ways that meet at one node can be compared.
    std::uint32_t Opening = 0;
    // The same for the two ways through one rectangle of it, and for no others among the zones attached together.
    std::uint32_t Rectangle = 0;
    ApertureFrame Frame;  // its normal points the way this leads
    float Area = 0.0f;    // square metres of the opening that are open
    float Depth = 0.0f;   // metres of wall it passes through
    AcousticLoss BlockedLoss = {};  // what stands in it takes this from whatever comes through
    // Of a way through a world link: carries where sound enters it to where that comes out.
    std::optional<Transform3f> Mapping = {};
};

// In order of From, those through one opening together.
using AcousticWays = std::vector<AcousticWay>;

// A position before the way as it is seen from beyond it, and one beyond it as seen from before. They differ only
// at a world link.
[[nodiscard]] inline Vec3d SeenFromBeyond(const AcousticWay& way, const Vec3d& before)
{
    return way.Mapping ? way.Mapping->TransformPoint(before) : before;
}
[[nodiscard]] inline Vec3d SeenFromBefore(const AcousticWay& way, const Vec3d& beyond)
{
    return way.Mapping ? way.Mapping->InverseTransformPoint(beyond) : beyond;
}

[[nodiscard]] std::span<const AcousticWay> WaysFrom(const AcousticWays& ways, std::uint32_t node);

// Both ways through every opening of the zone. Rectangles are numbered from `nextRectangle`, which moves past them.
[[nodiscard]] AcousticWays WaysWithin(ZoneId id, const AcousticZone& zone, std::uint32_t& nextRectangle);

struct AcousticZoneSide
{
    ZoneId Id;
    const AcousticZone& Zone;
    AcousticWays& Joins;  // gains the ways out of this zone
};

// Openings of a zone and their rectangles count up from 0, and those of docks and world links from here.
inline constexpr std::uint32_t kFirstJoinedOpening = 1u << 31;

// The most places of a dock tested for air on both sides. A larger dock is tested more sparsely.
inline constexpr std::uint32_t kMaxDockSamples = 256;
// Metres between them, where that many are enough.
inline constexpr float kDockSampleSpacing = 0.5f;

// Whether the air of `here`, which `normal` points out of, meets that of `there` at a place between them. Both are
// one zone for a place in one of its own openings.
[[nodiscard]] bool AirMeetsAt(const Vec3d& place, const Vec3d& normal, const AcousticZone& here,
                              const AcousticZone& there);

// Joins two zones wherever their air meets across a dock whose normal points out of `here` into `there`.
// Each connected part between the same two nodes is one opening, with a way for each rectangle it is cut into.
// Openings and rectangles are numbered from `nextOpening`, which moves past them.
void JoinAcrossDock(const ApertureFrame& dock, const AcousticZoneSide& here, const AcousticZoneSide& there,
                    std::uint32_t& nextOpening);

// The same for a world link between an aperture in `here` and one in `there`, which can be one zone, wherever there
// is air in front of both.
void JoinAcrossLink(const ApertureFrame& inHere, const ApertureFrame& inThere, const AcousticZoneSide& here,
                    const AcousticZoneSide& there, std::uint32_t& nextOpening);
