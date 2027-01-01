#include <math/geometry/3d/CubicSpline.h>

#include <math/Angle.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace
{
constexpr std::uint32_t kStationsPerSegment = 32;
constexpr float kShortestSegment = 1e-4f; // metres

CubicBezier SegmentBetween(const SplineKnot& from, const SplineKnot& to)
{
    const Vec3d third = (to.Position - from.Position) / 3.0f;
    const auto handle = [](const Vec3d& given, const Vec3d& straight) {
        return given.SqrMagnitude() > kShortestSegment * kShortestSegment ? given : straight;
    };
    return { .P0 = from.Position,
             .P1 = from.Position + handle(from.Leave, third),
             .P2 = to.Position + handle(to.Arrive, -third),
             .P3 = to.Position };
}

bool HasLength(const CubicBezier& curve)
{
    return std::max({ (curve.P1 - curve.P0).Magnitude(), (curve.P2 - curve.P0).Magnitude(),
                      (curve.P3 - curve.P0).Magnitude() }) > kShortestSegment;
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
    return UnitOr(curve.VelocityAt(t), UnitOr(curve.P3 - curve.P0, Vec3d::Forward()));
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

Vec3d TurnedAbout(const Vec3d& axis, const Vec3d& up, float radians)
{
    return up * std::cos(radians) + axis.Cross(up) * std::sin(radians);
}

float TurnBetween(const Vec3d& axis, const Vec3d& from, const Vec3d& to)
{
    return std::atan2(axis.Dot(from.Cross(to)), from.Dot(to));
}

float EasedShare(float share)
{
    return share * share * (3.0f - 2.0f * share);
}

// How far along the curve is `length` past `from`, which is known to be before `to`.
float ParameterPast(const CubicBezier& curve, float from, float to, double length, double whole)
{
    float t = from + (to - from) * static_cast<float>(length / whole);
    for (int correction = 0; correction < 2; ++correction)
        if (const float speed = curve.VelocityAt(t).Magnitude(); speed > 0.0f)
            t = std::clamp(t + static_cast<float>((length - LengthBetween(curve, from, t)) / speed), from, to);
    return t;
}

Vec3d UpOfFirst(const Vec3d& direction)
{
    return LevelUp(direction).value_or(
        UnitOr(Vec3d::Forward() - direction * direction.Dot(Vec3d::Forward()), Vec3d::Up()));
}
} // namespace

CubicSpline::CubicSpline(std::span<const SplineKnot> knots, bool closed)
    : Closed(closed)
{
    if (knots.empty())
        return;
    Only.Position = knots.front().Position;

    std::vector<float> rolls;
    const std::size_t count = closed ? knots.size() : knots.size() - 1;
    for (std::size_t knot = 0; knot < count; ++knot)
    {
        KnotDistances.push_back(Length());
        const SplineKnot& from = knots[knot];
        const SplineKnot& to = knots[(knot + 1) % knots.size()];
        const CubicBezier curve = SegmentBetween(from, to);
        if (!HasLength(curve))
            continue;
        AddSegment(curve);
        const bool closes = knot + 1 == knots.size();
        rolls.push_back(from.RollDegrees);
        rolls.push_back(closes ? from.RollDegrees + std::remainder(to.RollDegrees - from.RollDegrees, 360.0f)
                               : to.RollDegrees);
    }
    if (!closed)
        KnotDistances.push_back(Length());
    TurnUps(rolls);
}

void CubicSpline::AddSegment(const CubicBezier& curve)
{
    const auto segment = static_cast<std::uint32_t>(Segments.size());
    Segments.push_back(curve);
    Stations.push_back({ .Distance = Length(), .T = 0.0f, .Segment = segment });
    for (std::uint32_t step = 1; step <= kStationsPerSegment; ++step)
    {
        const float t = static_cast<float>(step) / static_cast<float>(kStationsPerSegment);
        const Station& last = Stations.back();
        Stations.push_back({ .Distance = last.Distance + LengthBetween(curve, last.T, t), .T = t, .Segment = segment });
    }
}

void CubicSpline::TurnUps(std::span<const float> rolls)
{
    Vec3d way = Vec3d::Forward();
    Vec3d up = Vec3d::Up();
    Vec3d firstWay = way;
    Vec3d firstUp = up;
    for (std::size_t segment = 0; segment < Segments.size(); ++segment)
    {
        const CubicBezier& curve = Segments[segment];
        const auto stations = std::span(Stations).subspan(segment * (kStationsPerSegment + 1), kStationsPerSegment + 1);
        const Vec3d leaves = DirectionAt(curve, 0.0f);
        const bool turnsACorner = segment > 0 && way.Dot(leaves) < 0.9999f;
        if (segment == 0)
            firstWay = leaves, firstUp = up = UpOfFirst(leaves);
        else
            up = turnsACorner ? LevelUp(leaves).value_or(CarriedUp(up, way, leaves)) : CarriedUp(up, way, leaves);

        way = leaves;
        for (Station& station : stations)
        {
            const Vec3d next = DirectionAt(curve, station.T);
            station.Up = up = CarriedUp(up, way, next);
            way = next;
        }

        const bool closes = Closed && segment + 1 == Segments.size();
        const Vec3d ends = LevelUp(way).value_or(closes ? CarriedUp(firstUp, firstWay, way) : up);
        const float turn = TurnBetween(way, up, ends);
        const float rollFrom = rolls[segment * 2];
        const float rollTo = rolls[segment * 2 + 1];
        const double start = stations.front().Distance;
        const double length = stations.back().Distance - start;
        for (Station& station : stations)
        {
            const float share = EasedShare(static_cast<float>((station.Distance - start) / length));
            const float roll = ToRadians(rollFrom + (rollTo - rollFrom) * share);
            station.Up = TurnedAbout(DirectionAt(curve, station.T), station.Up, turn * share + roll);
        }
        up = ends;
    }
}

SplinePoint CubicSpline::At(double distance) const
{
    if (Stations.empty())
        return Only;
    if (Closed)
    {
        distance = std::fmod(distance, Length());
        distance += distance < 0.0 ? Length() : 0.0;
    }
    distance = std::clamp(distance, 0.0, Length());

    const auto past = std::ranges::upper_bound(Stations, distance, {}, &Station::Distance);
    const Station& after = past != Stations.end() ? *past : Stations.back();
    const Station& before = *(&after - 1);
    const CubicBezier& curve = Segments[after.Segment];
    const double whole = after.Distance - before.Distance;
    const double length = distance - before.Distance;
    const float t = whole > 0.0 ? ParameterPast(curve, before.T, after.T, length, whole) : after.T;
    const float share = whole > 0.0 ? static_cast<float>(length / whole) : 1.0f;
    const Vec3d direction = DirectionAt(curve, t);
    const Vec3d up = before.Up + (after.Up - before.Up) * share;
    return { .Position = curve.PointAt(t),
             .Direction = direction,
             .Up = UnitOr(up - direction * up.Dot(direction), after.Up) };
}
