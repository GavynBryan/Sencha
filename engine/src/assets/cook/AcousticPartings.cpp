#include "AcousticPartings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    constexpr int kPlacesAlongEdge = 8;
    // The rest may stand open, for the rough edge of a cave or a pipe that runs under a gate.
    constexpr float kShareMet = 0.75f;

    // Whether something stands along the edge on the side of the parting that `outward` leads to. Looks from the
    // parting's middle line, because the edge can be deep in the wall: over an arch, or of a wide shutter.
    bool IsEdgeMet(const ApertureFrame& parting, const Vec2d& outward, std::span<const ApertureFrame> partings,
                   const TriangleBvh& geometry, float reach)
    {
        const Vec2d along(outward.Y, outward.X);
        const Vec2d half = parting.HalfExtents;
        int inAir = 0;
        int met = 0;
        for (int i = 0; i < kPlacesAlongEdge; ++i)
        {
            const float share = (static_cast<float>(i) + 0.5f) * 2.0f / static_cast<float>(kPlacesAlongEdge) - 1.0f;
            const Vec2d onMiddle(along.X * share * half.X, along.Y * share * half.Y);
            const Vec2d toEdge(outward.X * half.X, outward.Y * half.Y);
            const Vec3d middle = AperturePoint(parting, onMiddle);
            if (geometry.AirSegmentOccluded(parting.Origin, middle))
                continue;
            ++inAir;
            const Vec3d past = AperturePoint(parting, onMiddle + toEdge + outward * reach);
            const bool isLeafPast = std::ranges::any_of(partings, [&](const ApertureFrame& other)
                                                        { return &other != &parting && PointWithinApertureDepth(other, past, reach); });
            if (isLeafPast || geometry.AirSegmentOccluded(middle, past))
                ++met;
        }
        return inAir > 0 && static_cast<float>(met) >= static_cast<float>(inAir) * kShareMet;
    }
}

std::vector<ApertureFrame> FindShutPartings(std::span<const ApertureFrame> partings, const TriangleBvh& geometry,
                                            float reach)
{
    constexpr std::array kOutward{ Vec2d(1.0f, 0.0f), Vec2d(-1.0f, 0.0f), Vec2d(0.0f, 1.0f), Vec2d(0.0f, -1.0f) };
    std::vector<ApertureFrame> shut;
    for (const ApertureFrame& parting : partings)
    {
        if (!std::ranges::all_of(kOutward, [&](const Vec2d& outward)
                                 { return IsEdgeMet(parting, outward, partings, geometry, reach); }))
            continue;
        shut.push_back(parting);
        shut.back().HalfExtents = parting.HalfExtents + Vec2d(reach, reach) * 0.5f;
    }
    return shut;
}
