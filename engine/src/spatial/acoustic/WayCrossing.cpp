#include "WayCrossing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace
{
// What a turn costs, for each unit of 1 - cos(angle): one for a right angle, two for doubling back.
// Estimates nobody has listened to.
constexpr AcousticLoss kLossPerTurn{ .Decibels = 5.0f, .HighDecibels = 12.0f };
// Square metres from which an opening lets everything round its edge.
constexpr float kWideOpening = 4.0f;
// How much farther a route seems for each decibel it loses, so a short way through a slit can be
// worse than a long one through doorways.
constexpr float kMetresPerDecibel = 1.0f;
// Metres past an opening's plane where something counted before it is standing in it.
constexpr float kInOpening = 1.0f;
// The same for a world link, which has no depth: enough for what is about to be carried through it.
constexpr float kInLink = 0.1f;
constexpr float kNoDistance = 1.0e-4f;

// One of the four sides of an aperture's rectangle: which axis it stands off along, and which way.
struct Side
{
    float Vec2d::*Across;
    float Vec2d::*Along;
    float Sign;
};
constexpr std::array<Side, 4> kSides{ { { &Vec2d::X, &Vec2d::Y, 1.0f },
                                        { &Vec2d::X, &Vec2d::Y, -1.0f },
                                        { &Vec2d::Y, &Vec2d::X, 1.0f },
                                        { &Vec2d::Y, &Vec2d::X, -1.0f } } };

// Where one end of the crossing stands. Who is behind a link is swung round a side of it into its plane, which keeps
// how far they are from that side, and Turn is what sound turns by on the way.
struct Stand
{
    Vec3d Position;
    float Turn = 0.0f;
    const Side* Round = nullptr;
};

struct Stands
{
    std::array<Stand, 4> Each;
    std::size_t Count = 0;

    [[nodiscard]] std::span<const Stand> All() const { return std::span(Each).first(Count); }
};

bool StandsIn(const AcousticWay& way, const Vec3d& position, float metresPast)
{
    return metresPast > 0.0f && metresPast < (way.Mapping ? kInLink : kInOpening)
        && InsideApertureRectangle(way.Frame, ApertureCoordinates(way.Frame, position));
}

Stand SwungRound(const ApertureFrame& frame, const Vec3d& position, float metresBehind, const Side& side)
{
    Vec2d at = ApertureCoordinates(frame, position);
    const float half = frame.HalfExtents.*side.Across;
    const float beyond = side.Sign * (at.*side.Across) - half;
    const float radius = std::hypot(beyond, metresBehind);
    at.*side.Across = side.Sign * (half + radius);
    return { .Position = AperturePoint(frame, at), .Turn = 1.0f - beyond / radius, .Round = &side };
}

// A link is only open at its front, so who is behind it is reached round any of its four sides.
Stands StandsOf(const AcousticWay& way, const Vec3d& position, float metresPast)
{
    if (!way.Mapping || metresPast <= 0.0f || StandsIn(way, position, metresPast))
        return { .Each = { Stand{ .Position = position } }, .Count = 1 };
    Stands swung{ .Each = {}, .Count = kSides.size() };
    for (std::size_t side = 0; side < kSides.size(); ++side)
        swung.Each[side] = SwungRound(way.Frame, position, metresPast, kSides[side]);
    return swung;
}

// Where the shortest way from one position to the other touches the aperture's plane, held to its
// rectangle. Both may be on one side of it. Who stands in it already is not sent back to the plane.
Vec3d CrossingBetween(const AcousticWay& way, const Vec3d& from, const Vec3d& to)
{
    const float before = ApertureSignedDistance(way.Frame, from);
    const float after = ApertureSignedDistance(way.Frame, to);
    if (StandsIn(way, from, before))
        return from;
    if (StandsIn(way, to, -after))
        return to;
    const float both = std::abs(before) + std::abs(after);
    const float along = both > kNoDistance ? std::abs(before) / both : 0.5f;
    return NearestPointInAperture(way.Frame, Vec3d::Lerp(from, to, along));
}

// Where the shortest way from one position to the other touches that side.
Vec3d CrossingOn(const ApertureFrame& frame, const Side& side, const Vec3d& from, const Vec3d& to)
{
    const Vec2d start = ApertureCoordinates(frame, from);
    const Vec2d end = ApertureCoordinates(frame, to);
    const float line = side.Sign * (frame.HalfExtents.*side.Across);
    const float before = std::hypot(start.*side.Across - line, ApertureSignedDistance(frame, from));
    const float after = std::hypot(end.*side.Across - line, ApertureSignedDistance(frame, to));
    const float share = before + after > kNoDistance ? before / (before + after) : 0.5f;
    const float half = frame.HalfExtents.*side.Along;
    Vec2d crossing;
    crossing.*side.Across = line;
    crossing.*side.Along = std::clamp(std::lerp(start.*side.Along, end.*side.Along, share), -half, half);
    return AperturePoint(frame, crossing);
}

Vec3d HeadingOr(const Vec3d& from, const Vec3d& to, const Vec3d& otherwise)
{
    const Vec3d between = to - from;
    const float metres = between.Magnitude();
    return metres > kNoDistance ? between / metres : otherwise;
}

// Which way round is loudest, so that none takes over from another with a step in how loud it is.
float SeemsAsFarAs(const WayCrossing& crossing, float area)
{
    return (crossing.MetresTo + crossing.MetresFrom) * std::pow(10.0f, TurnLoss(crossing.Turn, area).Decibels / 20.0f);
}

WayCrossing CrossBetween(const AcousticWay& way, const Stand& from, const Stand& to, const Vec3d& heading)
{
    const Side* round = to.Round != nullptr ? to.Round : from.Round;
    const Vec3d crossing = round != nullptr ? CrossingOn(way.Frame, *round, from.Position, to.Position)
                                            : CrossingBetween(way, from.Position, to.Position);
    const Vec3d in = HeadingOr(from.Position, crossing, heading);
    const Vec3d out = HeadingOr(crossing, to.Position, in);
    const bool isRoundTwo = from.Round != nullptr && to.Round != nullptr;
    return { .Position = isRoundTwo ? NearestPointInAperture(way.Frame, from.Position) : crossing,
             .Heading = in,
             .MetresTo = Vec3d::Distance(from.Position, crossing),
             .MetresFrom = Vec3d::Distance(crossing, to.Position),
             .Turn = from.Turn + std::max(0.0f, 1.0f - in.Dot(out)) + to.Turn };
}
} // namespace

float CostOf(float metres, const AcousticLoss& loss)
{
    return metres + loss.Decibels * kMetresPerDecibel;
}

// A narrow opening only takes from what has to turn in it: what goes straight through is whole.
AcousticLoss TurnLoss(float turn, float area)
{
    const float narrow = 10.0f * std::log10(kWideOpening / std::clamp(area, 0.01f, kWideOpening));
    const float squeezed = narrow * std::min(turn, 1.0f);
    return { kLossPerTurn.Decibels * turn + squeezed, kLossPerTurn.HighDecibels * turn + squeezed };
}

WayCrossing CrossWay(const AcousticWay& way, const Vec3d& from, const Vec3d& to, const Vec3d& heading)
{
    WayCrossing best;
    float least = std::numeric_limits<float>::max();
    const Stands fromStands = StandsOf(way, from, ApertureSignedDistance(way.Frame, from));
    const Stands toStands = StandsOf(way, to, -ApertureSignedDistance(way.Frame, to));
    for (const Stand& near : fromStands.All())
        for (const Stand& far : toStands.All())
        {
            const WayCrossing crossing = CrossBetween(way, near, far, heading);
            const float seems = SeemsAsFarAs(crossing, way.Area);
            if (seems >= least)
                continue;
            least = seems;
            best = crossing;
        }
    return best;
}
