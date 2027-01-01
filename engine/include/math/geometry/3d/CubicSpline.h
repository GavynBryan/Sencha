#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/CubicBezier.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// A place a spline passes. The handles are offsets from it, and one of no length makes that side as straight as it can be.
struct SplineKnot
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Arrive = Vec3d::Zero();
    Vec3d Leave = Vec3d::Zero();
    // Turned about the way it goes, clockwise seen along it. More than a turn between two knots is that many turns.
    float RollDegrees = 0.0f;
};

struct SplinePoint
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    Vec3d Up = Vec3d::Up();
};

// A curve through knots, measured by the metres along it. docs/plans/splines.md, "The curve".
class CubicSpline
{
public:
    CubicSpline() = default;
    CubicSpline(std::span<const SplineKnot> knots, bool closed);

    [[nodiscard]] double Length() const { return Stations.empty() ? 0.0 : Stations.back().Distance; }
    [[nodiscard]] bool IsClosed() const { return Closed; }

    // Past an end it is that end, and on a closed one it goes round.
    [[nodiscard]] SplinePoint At(double distance) const;
    [[nodiscard]] double DistanceOfKnot(std::size_t knot) const { return KnotDistances[knot]; }

private:
    struct Station
    {
        double Distance = 0.0;
        float T = 0.0f;
        std::uint32_t Segment = 0;
        Vec3d Up = Vec3d::Up();
    };

    void AddSegment(const CubicBezier& curve);
    // `rolls` holds each segment's at its start and its end, in degrees.
    void TurnUps(std::span<const float> rolls);

    std::vector<CubicBezier> Segments; // those with any length
    std::vector<Station> Stations;     // a run for each segment, from its start to its end
    std::vector<double> KnotDistances;
    SplinePoint Only; // what a spline of no length is
    bool Closed = false;
};
