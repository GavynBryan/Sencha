#include <math/geometry/3d/CubicSpline.h>

#include <math/Angle.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <optional>

namespace
{
constexpr std::uint32_t kStepsPerStretch = 32;
constexpr float kShortestStretch = 1e-4f; // metres

bool HasLength(const CubicBezier& curve)
{
    return std::max({ (curve.P1 - curve.P0).Magnitude(), (curve.P2 - curve.P0).Magnitude(),
                      (curve.P3 - curve.P0).Magnitude() }) > kShortestStretch;
}

// Gauss-Legendre over five points: exact to far below a float for a stretch as short as one between stations.
double LengthBetween(const CubicBezier& curve, float from, float to)
{
    constexpr std::array<std::array<float, 2>, 5> kPoints{ { { 0.0f, 0.5688888889f },
                                                             { -0.5384693101f, 0.4786286705f },
                                                             { 0.5384693101f, 0.4786286705f },
                                                             { -0.9061798459f, 0.2369268851f },
                                                             { 0.9061798459f, 0.2369268851f } } };
    const float middle = (from + to) * 0.5f;
    const float half = (to - from) * 0.5f;
    double sum = 0.0;
    for (const auto& [at, weight] : kPoints)
        sum += static_cast<double>(weight) * curve.VelocityAt(middle + half * at).Magnitude();
    return sum * half;
}

Vec3d DirectionAt(const CubicBezier& curve, float t)
{
    // At an end that stands on its handle the way is to the next point along.
    const Vec3d whole = UnitOr(curve.P3 - curve.P0, Vec3d::Forward());
    return UnitOr(curve.VelocityAt(t), t < 0.5f ? UnitOr(curve.P2 - curve.P0, whole) : UnitOr(curve.P3 - curve.P1, whole));
}

// `up` turned by the least turn that takes the direction `from` to `to`. Straight back leaves it as it is.
Vec3d CarriedUp(const Vec3d& up, const Vec3d& from, const Vec3d& to)
{
    const float along = 1.0f + from.Dot(to);
    if (along < 1e-6f)
        return up;
    const Vec3d carried = up - (from + to) * (up.Dot(to) / along);
    return UnitOr(carried - to * carried.Dot(to), up);
}

// Nothing where the way is so nearly straight up or down that level says little.
std::optional<Vec3d> LevelUp(const Vec3d& direction)
{
    constexpr float kSteepest = 0.985f; // the sine of eighty degrees
    if (std::abs(direction.Dot(Vec3d::Up())) > kSteepest)
        return std::nullopt;
    return (Vec3d::Up() - direction * direction.Dot(Vec3d::Up())).Normalized();
}

// Level from side to side: the right way up, unless it came all but upside down, as at the top of a loop.
Vec3d UpAtKnot(const Vec3d& direction, const Vec3d& carried)
{
    constexpr float kUpsideDown = -0.5f; // the cosine of a hundred and twenty degrees
    const std::optional<Vec3d> level = LevelUp(direction);
    if (!level)
        return carried;
    return carried.Dot(*level) < kUpsideDown ? -*level : *level;
}

// `up` taken past a knot. At a corner it is level again and the same side up: the least turn from one way to the other
// can go over the top, as where a ramp doubles back.
Vec3d UpPastKnot(const Vec3d& up, const Vec3d& from, const Vec3d& to)
{
    constexpr float kSmooth = 0.9999f;
    const Vec3d carried = CarriedUp(up, from, to);
    if (from.Dot(to) > kSmooth)
        return carried;
    const std::optional<Vec3d> levelBefore = LevelUp(from);
    const std::optional<Vec3d> levelAfter = LevelUp(to);
    if (!levelBefore || !levelAfter)
        return UpAtKnot(to, carried);
    return up.Dot(*levelBefore) < 0.0f ? -*levelAfter : *levelAfter;
}

Vec3d TurnedAbout(const Vec3d& axis, const Vec3d& up, float radians)
{
    return up * std::cos(radians) + axis.Cross(up) * std::sin(radians);
}

float TurnBetween(const Vec3d& axis, const Vec3d& from, const Vec3d& to)
{
    constexpr float kHalfATurn = -0.9999f; // rounding must not choose which way round that is
    const float turn = std::atan2(axis.Dot(from.Cross(to)), from.Dot(to));
    return from.Dot(to) < kHalfATurn && turn < 0.0f ? turn + ToRadians(360.0f) : turn;
}

float EasedShare(float share)
{
    return share * share * (3.0f - 2.0f * share);
}

bool LeavesBehind(const CubicBezier& curve, const Vec3d& place, float t)
{
    return (curve.PointAt(t) - place).Dot(DirectionAt(curve, t)) >= 0.0f;
}

// Where the curve is `length` past `from`, which is known to be before `to`, of `whole` between the two.
float ParameterPast(const CubicBezier& curve, float from, float to, double length, double whole)
{
    constexpr int kMostCorrections = 16;
    const double closeEnough = 1e-6 * std::max(whole, 1.0);
    float low = from;
    float high = to;
    float t = from + (to - from) * static_cast<float>(length / whole);
    for (int correction = 0; correction < kMostCorrections; ++correction)
    {
        const double missing = length - LengthBetween(curve, from, t);
        if (std::abs(missing) < closeEnough)
            break;
        (missing > 0.0 ? low : high) = t;
        const float bySpeed = t + static_cast<float>(missing / curve.VelocityAt(t).Magnitude());
        t = bySpeed > low && bySpeed < high ? bySpeed : (low + high) * 0.5f;
    }
    return t;
}

// Where between `from` and `to` it stops coming nearer `place`, which it does at the one and no longer at the other.
float ParameterNearest(const CubicBezier& curve, const Vec3d& place, float from, float to)
{
    constexpr int kHalvings = 24; // as fine as a float
    for (int halving = 0; halving < kHalvings; ++halving)
    {
        const float middle = (from + to) * 0.5f;
        (LeavesBehind(curve, place, middle) ? to : from) = middle;
    }
    return from;
}

Vec3d UpOfFirst(const Vec3d& direction)
{
    return LevelUp(direction).value_or(
        UnitOr(Vec3d::Forward() - direction * direction.Dot(Vec3d::Forward()), Vec3d::Up()));
}
} // namespace

CubicBezier SplineStretch(const SplineKnot& from, const SplineKnot& to)
{
    const Vec3d third = (to.Position - from.Position) / 3.0f;
    const auto handle = [](const Vec3d& given, const Vec3d& straight) {
        return given.SqrMagnitude() > kShortestStretch * kShortestStretch ? given : straight;
    };
    return { .P0 = from.Position,
             .P1 = from.Position + handle(from.Leave, third),
             .P2 = to.Position + handle(to.Arrive, -third),
             .P3 = to.Position };
}

bool IsWithinReach(const SplineKnot& knot)
{
    const auto within = [](float value) { return std::abs(value) <= kSplineKnotReach; };
    const auto placed = [&](const Vec3d& place) { return within(place.X) && within(place.Y) && within(place.Z); };
    return placed(knot.Position) && placed(knot.Arrive) && placed(knot.Leave) && within(knot.RollDegrees);
}

CubicSpline::CubicSpline(std::span<const SplineKnot> knots, bool closed)
    : Closed(closed)
{
    if (knots.empty())
        return;
    WhenWithoutLength.Position = knots.front().Position;
    WhenWithoutLength.Up = TurnedAbout(Vec3d::Forward(), Vec3d::Up(), ToRadians(knots.front().RollDegrees));

    for (std::size_t knot = 0; knot < knots.size(); ++knot)
    {
        KnotDistances.push_back(Length());
        const bool isLast = knot + 1 == knots.size();
        if (isLast && !closed)
            break;
        const SplineKnot& from = knots[knot];
        const SplineKnot& to = knots[isLast ? 0 : knot + 1];
        if (const CubicBezier curve = SplineStretch(from, to); HasLength(curve))
            AddStretch(curve, ToRadians(from.RollDegrees),
                       ToRadians(SplineRollAtEnd(from, to, isLast)));
    }
    CarryUps();
}

float SplineRollAtEnd(const SplineKnot& from, const SplineKnot& to, bool joins)
{
    return joins ? from.RollDegrees + std::remainder(to.RollDegrees - from.RollDegrees, 360.0f) : to.RollDegrees;
}

float CubicSpline::LeastScaledBy(const Vec3d& scale) const
{
    float least = std::max({ std::abs(scale.X), std::abs(scale.Y), std::abs(scale.Z) });
    for (const Station& station : Stations)
    {
        const Vec3d way = DirectionAt(Stretches[station.Stretch].Curve, station.T);
        least = std::min(least, Vec3d(way.X * scale.X, way.Y * scale.Y, way.Z * scale.Z).Magnitude());
    }
    return least;
}

double CubicSpline::DistanceNearest(const Vec3d& place) const
{
    constexpr float kNearer = 1e-4f; // metres; less is the same, and the first is kept
    double nearest = 0.0;
    float apart = std::numeric_limits<float>::max();
    const auto consider = [&](const Station& after, const CubicBezier& curve, float t) {
        const float here = (curve.PointAt(t) - place).Magnitude();
        if (here >= apart - kNearer)
            return;
        apart = here;
        nearest = after.Distance + LengthBetween(curve, after.T, t);
    };
    for (std::size_t i = 0; i + 1 < Stations.size(); ++i)
    {
        const Station& from = Stations[i];
        const Station& to = Stations[i + 1];
        if (from.Stretch != to.Stretch)
            continue;
        const CubicBezier& curve = Stretches[from.Stretch].Curve;
        if (LeavesBehind(curve, place, from.T))
            consider(from, curve, from.T);
        else if (LeavesBehind(curve, place, to.T))
            consider(from, curve, ParameterNearest(curve, place, from.T, to.T));
        else if (to.T == 1.0f)
            consider(to, curve, to.T);
    }
    return nearest;
}

double CubicSpline::DistanceOfKnot(std::size_t knot) const
{
    assert(knot < KnotDistances.size());
    return KnotDistances[knot];
}

void CubicSpline::AddStretch(const CubicBezier& curve, float rollFrom, float rollTo)
{
    const auto stretch = static_cast<std::uint32_t>(Stretches.size());
    const double start = Length();
    Stations.push_back({ .Distance = start, .T = 0.0f, .Stretch = stretch });
    for (std::uint32_t step = 1; step <= kStepsPerStretch; ++step)
    {
        const Station last = Stations.back();
        const float t = static_cast<float>(step) / static_cast<float>(kStepsPerStretch);
        Stations.push_back({ .Distance = last.Distance + LengthBetween(curve, last.T, t), .T = t, .Stretch = stretch });
    }
    Stretches.push_back(
        { .Curve = curve, .Start = start, .End = Stations.back().Distance, .RollFrom = rollFrom, .RollTo = rollTo });
}

void CubicSpline::CarryUps()
{
    if (Stretches.empty())
        return;
    const Vec3d firstWay = DirectionAt(Stretches.front().Curve, 0.0f);
    const Vec3d firstUp = UpOfFirst(firstWay);
    Vec3d way = firstWay;
    Vec3d up = firstUp;
    for (Station& station : Stations)
    {
        Stretch& stretch = Stretches[station.Stretch];
        const Vec3d next = DirectionAt(stretch.Curve, station.T);
        up = station.T == 0.0f ? UpPastKnot(up, way, next) : CarriedUp(up, way, next);
        station.CarriedUp = up;
        way = next;
        if (station.T < 1.0f)
            continue;

        const bool closes = Closed && &station == &Stations.back();
        const Vec3d atKnot = closes ? UpPastKnot(firstUp, firstWay, way) : UpAtKnot(way, up);
        stretch.Turn = TurnBetween(way, up, atKnot);
        up = atKnot;
    }
}

SplinePoint CubicSpline::At(double distance) const
{
    assert(std::isfinite(distance));
    if (Stretches.empty())
        return WhenWithoutLength;
    if (Closed)
    {
        distance = std::fmod(distance, Length());
        distance += distance < 0.0 ? Length() : 0.0;
    }
    distance = std::clamp(distance, 0.0, Length());

    const auto past = std::ranges::upper_bound(Stations, distance, {}, &Station::Distance);
    const Station& after = past != Stations.end() ? *past : Stations.back();
    const Station& before = *(&after - 1);
    const Stretch& stretch = Stretches[after.Stretch];
    const double whole = after.Distance - before.Distance;
    const double length = distance - before.Distance;
    const float t = whole > 0.0 ? ParameterPast(stretch.Curve, before.T, after.T, length, whole) : after.T;
    const float between = whole > 0.0 ? static_cast<float>(length / whole) : 1.0f;
    const Vec3d direction = DirectionAt(stretch.Curve, t);
    const Vec3d carried = before.CarriedUp + (after.CarriedUp - before.CarriedUp) * between;
    const Vec3d up = UnitOr(carried - direction * carried.Dot(direction), after.CarriedUp);

    const float share = EasedShare(static_cast<float>((distance - stretch.Start) / (stretch.End - stretch.Start)));
    const float turned = stretch.Turn * share + stretch.RollFrom + (stretch.RollTo - stretch.RollFrom) * share;
    return { .Position = stretch.Curve.PointAt(t), .Direction = direction, .Up = TurnedAbout(direction, up, turned) };
}
