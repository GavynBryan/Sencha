#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <spatial/acoustic/AcousticZone.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <span>
#include <vector>

// An opening as sound meets it from one side: a way out of one node into another, of the same zone
// or, at a dock, of the next.
struct AcousticWay
{
    std::uint32_t From = kNoAcousticNode;
    ZoneId ToZone;
    std::uint32_t To = kNoAcousticNode;
    ApertureFrame Frame;  // its normal points the way this leads
    float Area = 0.0f;    // square metres that are open
};

// In order of From.
using AcousticWays = std::vector<AcousticWay>;

[[nodiscard]] std::span<const AcousticWay> WaysFrom(const AcousticWays& ways, std::uint32_t node);

// Both ways through every opening of the zone.
[[nodiscard]] AcousticWays WaysWithin(ZoneId id, const AcousticZone& zone);

struct AcousticZoneSide
{
    ZoneId Id;
    const AcousticZone& Zone;
    AcousticWays& Joins;  // gains the ways out of this zone
};

// The most places of a dock tested for air on both sides. A larger dock is tested more sparsely.
inline constexpr std::uint32_t kMaxDockSamples = 256;
// Metres between them, at least.
inline constexpr float kDockSampleSpacing = 0.5f;

// Joins two zones wherever their air meets across a dock whose normal points out of `here` into `there`.
// Each connected part between the same two nodes is a way of its own.
void JoinAcrossDock(const ApertureFrame& dock, const AcousticZoneSide& here, const AcousticZoneSide& there);
