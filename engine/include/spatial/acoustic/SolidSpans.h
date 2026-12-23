#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <math/spatial/TriangleBvh.h>

#include <cstdint>
#include <span>
#include <vector>

struct AcousticZone;

// Where a line enters or leaves something solid.
struct SolidCrossing
{
    float Distance = 0.0f;  // metres from the line's start
    GameplayTagId Surface;  // what it is made of; invalid when that has no name
    bool Entering = false;
};

// A stretch of a line inside something solid, in metres from its start. A
// surface with no far side is a stretch of no length.
struct SolidSpan
{
    float Enter = 0.0f;
    float Leave = 0.0f;
    GameplayTagId Surface;
};

// What a line passes through. Kept from one line to the next, it allocates only to grow.
struct SolidLine
{
    std::vector<SolidCrossing> Crossings;
    std::vector<SolidSpan> Spans;

    void Clear()
    {
        Crossings.clear();
        Spans.clear();
    }

    std::vector<TriangleBvhCrossing> OfOneZone;  // used while a zone's crossings are added
    std::vector<SolidCrossing> Entered;          // used while they are paired
};

// Adds what the line crosses of the zone's own surfaces, `surfaceTags` being what its material
// numbers mean. Zones a line passes through each add theirs before the crossings are paired.
void AppendSolidCrossings(const AcousticZone& zone, std::span<const GameplayTagId> surfaceTags, const Vec3d& from,
                          const Vec3d& to, SolidLine& line);

// Fills Spans from Crossings, which it sorts: each surface entered with the one left again, nearest
// first. Solids that overlap count once, as the surface entered first.
void PairSolidCrossings(SolidLine& line);

// How much a surface stops: some for each solid of it entered, and more for each metre.
struct SolidLoss
{
    GameplayTagId Surface;
    float DecibelsPerSolid = 12.0f;
    float DecibelsPerMetre = 25.0f;
};

// A surface none of `losses` names takes SolidLoss's own values.
[[nodiscard]] float SolidLossDecibels(std::span<const SolidSpan> spans, std::span<const SolidLoss> losses);
