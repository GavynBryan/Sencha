#include "AcousticPartings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    constexpr int kPlacesAlongEdge = 8;
    // The rest may stand open, for the rough edge of a cave or a pipe that runs under a gate.
    constexpr float kShareMet = 0.75f;

    // Where on the parting to look from: its middle, or halfway to an edge when a post stands there.
    Vec2d PlaceInAir(const ApertureFrame& parting, const TriangleBvh& geometry)
    {
        constexpr double kFarther = 1.0e4;
        const Vec2d aside = parting.HalfExtents * 0.5f;
        for (const Vec2d& place : { Vec2d(0.0f, 0.0f), Vec2d(aside.X, 0.0f), Vec2d(0.0f, aside.Y) })
            if (!geometry.FirstHitIsBackface(AperturePoint(parting, place), parting.Normal, kFarther))
                return place;
        return {};
    }

    // Whether something stands along the edge on the side of the parting that `outward` leads to. Looks from well
    // inside the parting, because the edge can be deep in the wall: over an arch, or of a wide shutter. Places that
    // are themselves behind something, seen from `inAir`, are left out.
    bool IsEdgeMet(const ApertureFrame& parting, const Vec2d& inAir, const Vec2d& outward,
                   std::span<const ApertureFrame> partings, const TriangleBvh& geometry, float reach)
    {
        const Vec2d along(std::abs(outward.Y), std::abs(outward.X));
        const Vec2d across(std::abs(outward.X), std::abs(outward.Y));
        const Vec2d half = parting.HalfExtents;
        int seen = 0;
        int met = 0;
        for (int i = 0; i < kPlacesAlongEdge; ++i)
        {
            const float share = (static_cast<float>(i) + 0.5f) * 2.0f / static_cast<float>(kPlacesAlongEdge) - 1.0f;
            const Vec2d alongEdge(along.X * share * half.X, along.Y * share * half.Y);
            const Vec3d inside = AperturePoint(parting, alongEdge + Vec2d(across.X * inAir.X, across.Y * inAir.Y));
            if (geometry.AirSegmentOccluded(AperturePoint(parting, inAir), inside))
                continue;
            ++seen;
            const Vec2d toEdge(outward.X * (half.X + reach), outward.Y * (half.Y + reach));
            const Vec3d past = AperturePoint(parting, alongEdge + toEdge);
            const bool isLeafPast = std::ranges::any_of(partings, [&](const ApertureFrame& other)
                                                        { return &other != &parting && PointWithinApertureDepth(other, past, reach); });
            if (isLeafPast || geometry.AirSegmentOccluded(inside, past))
                ++met;
        }
        return seen > 0 && static_cast<float>(met) >= static_cast<float>(seen) * kShareMet;
    }
}

std::vector<ApertureFrame> FindShutPartings(std::span<const ApertureFrame> partings, const TriangleBvh& geometry,
                                            float reach)
{
    constexpr std::array kOutward{ Vec2d(1.0f, 0.0f), Vec2d(-1.0f, 0.0f), Vec2d(0.0f, 1.0f), Vec2d(0.0f, -1.0f) };
    std::vector<ApertureFrame> shut;
    for (const ApertureFrame& parting : partings)
    {
        const Vec2d inAir = PlaceInAir(parting, geometry);
        if (!std::ranges::all_of(kOutward, [&](const Vec2d& outward)
                                 { return IsEdgeMet(parting, inAir, outward, partings, geometry, reach); }))
            continue;
        shut.push_back(parting);
        shut.back().HalfExtents = parting.HalfExtents + Vec2d(reach, reach) * 0.5f;
    }
    return shut;
}
