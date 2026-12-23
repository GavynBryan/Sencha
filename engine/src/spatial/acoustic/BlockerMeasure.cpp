#include <spatial/acoustic/BlockerMeasure.h>

#include <math/spatial/TriangleBvh.h>
#include <physics/PhysicsQueries.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr int kRaysAcross = 8;
// Metres past the wall that have to be clear of it for a place in the rectangle to count as open.
constexpr float kPastWall = 0.05f;

float DecibelsAlong(const Vec3d& from, const Vec3d& direction, float metres,
                    std::span<const StandingBlocker> strongestFirst, const PhysicsQueries& bodies)
{
    for (const StandingBlocker& blocker : strongestFirst)
    {
        // A curtain that lets characters through is a trigger.
        const PhysicsQueryFilter onlyIt{ .IncludeTriggers = true, .OnlyEntities = { &blocker.Entity, 1 } };
        if (bodies.Raycast(from, direction, metres, onlyIt).Hit)
            return blocker.Decibels;
    }
    return 0.0f;
}

// Adds up sound as energy, so what little is open counts for most.
class EnergyThrough
{
public:
    void Add(float decibels)
    {
        Sum += std::pow(10.0f, -decibels / 10.0f);
        ++Count;
    }
    [[nodiscard]] float Decibels() const
    {
        const float through = Count > 0 ? Sum / static_cast<float>(Count) : 1.0f;
        const float least = std::pow(10.0f, -kMostBlocked / 10.0f);
        return std::max(0.0f, -10.0f * std::log10(std::max(through, least)));
    }

private:
    float Sum = 0.0f;
    int Count = 0;
};
} // namespace

AcousticLoss MeasureBlockers(const AcousticWay& way, std::span<const TriangleBvh* const> walls,
                             std::span<const StandingBlocker> strongestFirst, const PhysicsQueries& bodies)
{
    if (strongestFirst.empty())
        return {};
    const Vec3d toEdgeOfWall = way.Frame.Normal * (way.Depth * 0.5f + kPastWall);
    const float reach = way.Depth * 0.5f + kBlockerReach;
    EnergyThrough whole;
    EnergyThrough highs;
    for (int ray = 0; ray < kRaysAcross * kRaysAcross; ++ray)
    {
        const auto across = [](int place) { return (static_cast<float>(place) + 0.5f) * 2.0f / kRaysAcross - 1.0f; };
        const Vec3d middle = AperturePoint(way.Frame, { across(ray % kRaysAcross) * way.Frame.HalfExtents.X,
                                                        across(ray / kRaysAcross) * way.Frame.HalfExtents.Y });
        const bool isWall = std::ranges::any_of(walls, [&](const TriangleBvh* wall) {
            return wall->AirSegmentOccluded(middle - toEdgeOfWall, middle + toEdgeOfWall);
        });
        if (isWall)
            continue;
        const float decibels =
            DecibelsAlong(middle - way.Frame.Normal * reach, way.Frame.Normal, reach * 2.0f, strongestFirst, bodies);
        const AcousticLoss loss = LossThroughSolid(decibels);
        whole.Add(loss.Decibels);
        highs.Add(loss.HighDecibels);
    }
    return { .Decibels = whole.Decibels(), .HighDecibels = highs.Decibels() };
}
