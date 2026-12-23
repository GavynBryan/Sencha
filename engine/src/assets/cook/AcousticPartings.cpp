#include "AcousticPartings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    constexpr int kPlacesAlongEdge = 8;
    // The rest may stand open, for the rough edge of a cave or a pipe that runs under a gate.
    constexpr int kPlacesMet = 6;

    bool IsInLeaf(const ApertureFrame& leaf, const Vec3d& place, float reach)
    {
        return std::abs(ApertureSignedDistance(leaf, place)) < reach * 0.5f
            && InsideApertureRectangle(leaf, ApertureCoordinates(leaf, place));
    }

    // Whether something stands along the edge on the side of the parting that `outward` leads to.
    bool IsEdgeMet(const ApertureFrame& parting, const Vec2d& outward, std::span<const ApertureFrame> partings,
                   const TriangleBvh& geometry, float reach)
    {
        const Vec2d along(outward.Y, outward.X);
        const Vec2d half = parting.HalfExtents;
        // From inside it, because a door can go a little way into its frame.
        const float fromEdge = std::min(reach, std::abs(outward.Dot(half)));
        int met = 0;
        for (int i = 0; i < kPlacesAlongEdge; ++i)
        {
            const float share = (static_cast<float>(i) + 0.5f) * 2.0f / static_cast<float>(kPlacesAlongEdge) - 1.0f;
            const Vec2d edge((outward.X + along.X * share) * half.X, (outward.Y + along.Y * share) * half.Y);
            const Vec3d inside = AperturePoint(parting, edge - outward * fromEdge);
            const Vec3d past = AperturePoint(parting, edge + outward * reach);
            const bool isLeafPast = std::ranges::any_of(partings, [&](const ApertureFrame& other)
                                                        { return &other != &parting && IsInLeaf(other, past, reach); });
            if (isLeafPast || geometry.AirSegmentOccluded(inside, past))
                ++met;
        }
        return met >= kPlacesMet;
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
