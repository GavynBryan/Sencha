#pragma once

#include <math/Vec.h>

#include <cstdint>
#include <span>
#include <vector>

struct AcousticZone;

// Where a line enters or leaves something solid.
struct SolidCrossing
{
    float Distance = 0.0f;  // metres from the line's start
    std::uint16_t Material = 0;
    bool Entering = false;
};

// A stretch of a line inside something solid, in metres from its start. A
// surface with no far side is a stretch of no length.
struct SolidSpan
{
    float Enter = 0.0f;
    float Leave = 0.0f;
    std::uint16_t Material = 0;
};

// Adds what the line crosses of the zone's own surfaces. Zones a line passes
// through each add theirs before the crossings are paired.
void AppendSolidCrossings(const AcousticZone& zone, const Vec3d& from, const Vec3d& to,
                          std::vector<SolidCrossing>& crossings);

// Pairs each surface entered with the one left again, nearest first. Solids that
// overlap count once, as the material entered first. Sorts `crossings`.
[[nodiscard]] std::vector<SolidSpan> PairSolidCrossings(std::vector<SolidCrossing>& crossings);

// How much a material stops: some for each solid of it entered, and more for each metre.
struct SolidLoss
{
    float DecibelsPerSolid = 12.0f;
    float DecibelsPerMetre = 25.0f;
};

// `losses` is indexed by material; one past its end takes SolidLoss's own values.
[[nodiscard]] float SolidLossDecibels(std::span<const SolidSpan> spans, std::span<const SolidLoss> losses);
