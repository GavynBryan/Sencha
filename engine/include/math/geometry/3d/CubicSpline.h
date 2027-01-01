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
    // Turned about the way it goes, clockwise seen along it. More than a turn between two knots is that many turns,
    // but from the last of a closed one back to the first it turns the shorter way.
    float RollDegrees = 0.0f;

    bool operator==(const SplineKnot&) const = default;
};

// The most a knot's place and handles are, in metres along each axis, and its roll, in degrees.
inline constexpr float kSplineKnotReach = 1'000'000.0f;

// A curve is made only through knots this is true of. Nothing that is not a number is within it.
[[nodiscard]] bool IsWithinReach(const SplineKnot& knot);

// The curve from one knot to the next; a handle of no length reaches a third of the way there.
[[nodiscard]] CubicBezier SplineStretch(const SplineKnot& from, const SplineKnot& to);

// The roll the curve has come to where it reaches `to`: on from the one before, and the shorter way where a closed curve
// joins its first knot.
[[nodiscard]] float SplineRollAtEnd(const SplineKnot& from, const SplineKnot& to, bool joins);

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

    [[nodiscard]] double Length() const { return Stretches.empty() ? 0.0 : Stretches.back().End; }
    [[nodiscard]] bool IsClosed() const { return Closed; }

    // Past an end it is that end, and on a closed one it goes round. `distance` is finite.
    [[nodiscard]] SplinePoint At(double distance) const;

    // Where it passes nearest `place`, the first such where it does so twice. Every station is looked at.
    [[nodiscard]] double DistanceNearest(const Vec3d& place) const;

    // The shortest a metre of it becomes anywhere under `scale`, which is along the curve's own axes.
    [[nodiscard]] float LeastScaledBy(const Vec3d& scale) const;

    [[nodiscard]] std::size_t KnotCount() const { return KnotDistances.size(); }
    [[nodiscard]] double DistanceOfKnot(std::size_t knot) const;

private:
    // From one knot to the next, where there is any way between them. Angles are in radians.
    struct Stretch
    {
        CubicBezier Curve;
        double Start = 0.0;
        double End = 0.0;
        float Turn = 0.0f; // what brings the up it is carried with to that of its last knot
        float RollFrom = 0.0f;
        float RollTo = 0.0f;
    };

    struct Station
    {
        double Distance = 0.0;
        float T = 0.0f;
        std::uint32_t Stretch = 0;
        Vec3d CarriedUp = Vec3d::Up(); // from the stretch's first knot, neither turned nor rolled
    };

    void AddStretch(const CubicBezier& curve, float rollFrom, float rollTo);
    void CarryUps();

    std::vector<Stretch> Stretches;
    std::vector<Station> Stations; // the same number for each stretch, from its start to its end
    std::vector<double> KnotDistances;
    SplinePoint WhenWithoutLength;
    bool Closed = false;
};
