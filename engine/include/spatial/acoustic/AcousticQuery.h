#pragma once

#include <math/Vec.h>
#include <spatial/acoustic/AcousticWalk.h>
#include <spatial/acoustic/SolidSpans.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

class AcousticMaterials;

enum class AcousticArrivalKind : std::uint8_t
{
    Direct,   // nothing in the way
    Through,  // the straight line, through what is solid or stands in an opening
    Around,   // round what is in the way, or through a world link
};

// One way a sound is heard. Several are heard together, each as loud as its own distance and loss.
struct AcousticArrival
{
    AcousticArrivalKind Kind = AcousticArrivalKind::Direct;
    AcousticRoute Route;
};

// Which way something `offset` metres away seems to be. Shorter than 1 within a metre, where it comes
// from all sides, so that passing by it does not flip it from one side to the other.
[[nodiscard]] inline Vec3d DirectionHeard(const Vec3d& offset)
{
    constexpr float kAllAroundMetres = 1.0f;
    return offset / std::max(offset.Magnitude(), kAllAroundMetres);
}

// Every arrival of one Ask heard together: its amplitude as a share of the sound's own, and which
// way it seems to come from, shorter the more it comes from all sides.
struct AcousticMix
{
    float Gain = 0.0f;
    float HighGain = 0.0f;
    Vec3d Toward = Vec3d::Zero();
};

// The route that says how far off the sound seems to be. Shorter than the straight line only through a world link.
[[nodiscard]] inline const AcousticRoute& NearestRoute(std::span<const AcousticArrival> arrivals)
{
    return std::ranges::min_element(arrivals, {}, [](const AcousticArrival& arrival) { return arrival.Route.Metres; })
        ->Route;
}

// How far off, with nothing in the way, a sound would be as loud as the loudest of these. What hears by a reach in
// metres hears what seems no farther than that.
[[nodiscard]] inline float SeemsAsFarAs(std::span<const AcousticArrival> arrivals)
{
    float least = std::numeric_limits<float>::infinity();
    for (const AcousticArrival& arrival : arrivals)
        least = std::min(least, SeemsAsFarAs(arrival.Route.Metres, arrival.Route.Loss.Decibels));
    return least;
}

// `gainAt(metres)` is how loud the sound is that far off with nothing in the way, and what is in the
// way never makes it louder. `here` is the position the query stood at.
template <typename GainAt>
[[nodiscard]] AcousticMix MixArrivals(std::span<const AcousticArrival> arrivals, const Vec3d& here,
                                      const GainAt& gainAt)
{
    float energy = 0.0f;
    float highs = 0.0f;
    Vec3d toward = Vec3d::Zero();
    for (const AcousticArrival& arrival : arrivals)
    {
        const float gain = gainAt(arrival.Route.Metres);
        const float heard = gain * gain * std::pow(10.0f, -arrival.Route.Loss.Decibels / 10.0f);
        energy += heard;
        highs += gain * gain * std::pow(10.0f, -arrival.Route.Loss.HighDecibels / 10.0f);
        toward += DirectionHeard(arrival.Route.FirstPoint - here) * heard;
    }
    if (energy <= 0.0f)
        return {};
    const float clear = gainAt(NearestRoute(arrivals).Metres);
    return { .Gain = std::min(std::sqrt(energy), clear),
             .HighGain = std::min(std::sqrt(highs), clear),
             .Toward = toward / energy };
}

// How sound gets from one position to another through the zones attached: how far it goes, what it
// loses, and where it comes from at either end. It names no listener and no sound, so what plays
// a sound and what perceives one get the same answer.
class AcousticQuery
{
public:
    // The position every Ask is about, until the next call. It can be the one who hears or the
    // sound, whichever is asked about more often.
    // What is gone farther than `mostMetres` to an opening for is not heard round corners.
    void StandAt(const AcousticZones& zones, const Vec3d& position, float mostMetres = AcousticWalk::kMostMetres)
    {
        Walk.StandAt(zones, position, mostMetres);
    }

    // Every way sound goes between there and `other`: Direct or Through, and then at most
    // AcousticWalk::kMostRoutes Around, after Direct only those through world links. Good until the next call.
    // Needs an earlier StandAt.
    [[nodiscard]] std::span<const AcousticArrival> Ask(const Vec3d& other, const AcousticMaterials& materials);

    [[nodiscard]] const AcousticWalk& Walked() const { return Walk; }
    // What the last Ask's straight line passed through, in metres from where the query stands.
    [[nodiscard]] std::span<const SolidSpan> Solids() const { return Line.Spans; }

private:
    void FindSolids(const Vec3d& other);
    void FindCrossedRectangles(const Vec3d& other);
    [[nodiscard]] AcousticLoss LossOfCrossed() const;
    void ApplyEdgeLosses(const Vec3d& other);
    // Of the edges a route through a world link crosses on its way to `other`.
    [[nodiscard]] float EdgeDecibelsByLink(const AcousticRoute& route, const Vec3d& other) const;
    void AskAround(const Vec3d& other);
    [[nodiscard]] bool GoesPastWhereCrossed(const AcousticRoute& route, EntityId blocker) const;
    [[nodiscard]] bool IsAlongLine(const AcousticRoute& route) const;

    AcousticWalk Walk;
    SolidLine Line;
    std::vector<BlockedRectangle> CrossedRectangles;  // by the last Ask's straight line, those of one blocker together
    std::vector<AcousticPlace> Places;
    std::vector<AcousticArrival> Arrivals;
};
