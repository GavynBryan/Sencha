#include <spatial/acoustic/BlockerMeasure.h>

#include <math/spatial/TriangleBvh.h>
#include <physics/PhysicsQueries.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
// Metres past the wall that have to be clear for a place in the rectangle to count as open.
constexpr float kPastWall = 0.05f;

Vec3d PlaceOf(const ApertureFrame& frame, std::size_t ray)
{
    const auto share = [](std::size_t part)
    { return (static_cast<float>(part) + 0.5f) * 2.0f / static_cast<float>(kRaysAcross) - 1.0f; };
    return AperturePoint(frame, { share(ray % kRaysAcross) * frame.HalfExtents.X,
                                  share(ray / kRaysAcross) * frame.HalfExtents.Y });
}

float DecibelsAlong(const Vec3d& from, const Vec3d& direction, float metres,
                    std::span<StandingBlocker> strongestFirst, const PhysicsQueries& bodies)
{
    StandingBlocker* strongest = nullptr;
    StandingBlocker* nearest = nullptr;
    float along = 0.0f;
    for (StandingBlocker& blocker : strongestFirst)
    {
        const std::optional<float> met = bodies.RaycastBody(blocker.Body, from, direction, metres);
        if (!met)
            continue;
        if (strongest == nullptr)
            strongest = &blocker;
        const float fromMiddle = *met - metres * 0.5f;
        if (nearest == nullptr || std::abs(fromMiddle) < std::abs(along))
        {
            nearest = &blocker;
            along = fromMiddle;
        }
    }
    if (strongest == nullptr)
        return 0.0f;
    ++strongest->Covered;
    ++nearest->Nearest;
    nearest->NearestAlongSum += along;
    return strongest->Decibels;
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

std::bitset<kRaysThrough> FindOpenPlaces(const AcousticWay& way, const AcousticZone& here, const AcousticZone& there)
{
    const Vec3d toPastWall = way.Frame.Normal * (way.Depth * 0.5f + kPastWall);
    std::bitset<kRaysThrough> open;
    for (std::size_t ray = 0; ray < kRaysThrough; ++ray)
    {
        const Vec3d place = PlaceOf(way.Frame, ray);
        open[ray] = !here.Surfaces.AirSegmentOccluded(place - toPastWall, place + toPastWall)
                 && AirMeetsAt(place, way.Frame.Normal, here, there);
    }
    return open;
}

AcousticLoss MeasureBlockers(const AcousticWay& way, const std::bitset<kRaysThrough>& open,
                             std::span<StandingBlocker> strongestFirst, const PhysicsQueries& bodies)
{
    if (strongestFirst.empty())
        return {};
    const float reach = way.Depth * 0.5f + kBlockerReach;
    EnergyThrough whole;
    EnergyThrough highs;
    for (std::size_t ray = 0; ray < kRaysThrough; ++ray)
    {
        if (!open[ray])
            continue;
        const Vec3d from = PlaceOf(way.Frame, ray) - way.Frame.Normal * reach;
        const AcousticLoss loss =
            LossThroughSolid(DecibelsAlong(from, way.Frame.Normal, reach * 2.0f, strongestFirst, bodies));
        whole.Add(loss.Decibels);
        highs.Add(loss.HighDecibels);
    }
    return { .Decibels = whole.Decibels(), .HighDecibels = highs.Decibels() };
}
