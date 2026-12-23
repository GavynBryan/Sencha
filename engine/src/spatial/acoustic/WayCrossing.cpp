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

// A turn takes all it can from this many metres after the sound starts and before it ends.
constexpr float kFullTurn = 0.5f;

// One of the four sides of an aperture's rectangle.
struct Side
{
    Vec2d Outward;
    Vec2d Along;
};
constexpr std::array<Side, 4> kSides{ { { Vec2d(1.0f, 0.0f), Vec2d(0.0f, 1.0f) },
                                        { Vec2d(-1.0f, 0.0f), Vec2d(0.0f, 1.0f) },
                                        { Vec2d(0.0f, 1.0f), Vec2d(1.0f, 0.0f) },
                                        { Vec2d(0.0f, -1.0f), Vec2d(1.0f, 0.0f) } } };

// One end of the crossing, in the aperture's plane once it is swung there from behind, and what sound turns by on
// the way there.
struct CrossingEnd
{
    Vec3d Position;
    float Turn = 0.0f;
};

bool StandsIn(const AcousticWay& way, const Vec3d& position, float metresPast)
{
    return metresPast > 0.0f && metresPast < (way.Mapping ? kInLink : kInOpening)
        && InsideApertureRectangle(way.Frame, ApertureCoordinates(way.Frame, position));
}

// A link is only open at its front, so who stands farther past it than in it has to be reached round a side.
bool IsBehindLink(const AcousticWay& way, const Vec3d& position, float metresPast)
{
    return way.Mapping && metresPast > 0.0f && !StandsIn(way, position, metresPast);
}

float HalfExtentAlong(const ApertureFrame& frame, const Vec2d& axis)
{
    return std::abs(frame.HalfExtents.Dot(axis));
}

// Keeps how far the position is from that side.
CrossingEnd SwungRound(const ApertureFrame& frame, const Vec3d& position, const Side& side)
{
    const Vec2d at = ApertureCoordinates(frame, position);
    const float half = HalfExtentAlong(frame, side.Outward);
    const float beyond = at.Dot(side.Outward) - half;
    const float metres = std::hypot(beyond, ApertureSignedDistance(frame, position));
    const Vec2d swung = side.Outward * (half + metres) + side.Along * at.Dot(side.Along);
    return { .Position = AperturePoint(frame, swung), .Turn = 1.0f - beyond / metres };
}

struct LineCrossing
{
    Vec3d Position;
    bool IsInside = true;  // false when the line misses the rectangle, and Position is the nearest in it
};

// Where the line from one position to the other meets the aperture's plane. Both may be on one side of it. Who stands
// in it already is not sent back to the plane.
LineCrossing CrossingBetween(const AcousticWay& way, const Vec3d& from, const Vec3d& to)
{
    const float before = ApertureSignedDistance(way.Frame, from);
    const float after = ApertureSignedDistance(way.Frame, to);
    if (StandsIn(way, from, before))
        return { from };
    if (StandsIn(way, to, -after))
        return { to };
    const float both = std::abs(before) + std::abs(after);
    const Vec3d met = Vec3d::Lerp(from, to, both > kNoDistance ? std::abs(before) / both : 0.5f);
    return { .Position = NearestPointInAperture(way.Frame, met),
             .IsInside = InsideApertureRectangle(way.Frame, ApertureCoordinates(way.Frame, met)) };
}

// Where the shortest way from one position to the other touches that side.
Vec3d CrossingOn(const ApertureFrame& frame, const Side& side, const Vec3d& from, const Vec3d& to)
{
    const Vec2d start = ApertureCoordinates(frame, from);
    const Vec2d end = ApertureCoordinates(frame, to);
    const float line = HalfExtentAlong(frame, side.Outward);
    const float before = std::hypot(start.Dot(side.Outward) - line, ApertureSignedDistance(frame, from));
    const float after = std::hypot(end.Dot(side.Outward) - line, ApertureSignedDistance(frame, to));
    const float share = before + after > kNoDistance ? before / (before + after) : 0.5f;
    const float half = HalfExtentAlong(frame, side.Along);
    const float along = std::clamp(std::lerp(start.Dot(side.Along), end.Dot(side.Along), share), -half, half);
    return AperturePoint(frame, side.Outward * line + side.Along * along);
}

Vec3d HeadingOr(const Vec3d& from, const Vec3d& to, const Vec3d& otherwise)
{
    const Vec3d between = to - from;
    const float metres = between.Magnitude();
    return metres > kNoDistance ? between / metres : otherwise;
}

// A narrow opening only takes from what has to turn in it: what goes straight through is whole.
AcousticLoss TurnLoss(float turn, float area)
{
    const float narrow = 10.0f * std::log10(kWideOpening / std::clamp(area, 0.01f, kWideOpening));
    const float squeezed = narrow * std::min(turn, 1.0f);
    return { kLossPerTurn.Decibels * turn + squeezed, kLossPerTurn.HighDecibels * turn + squeezed };
}

WayCrossing CrossAt(const AcousticWay& way, const WayEnds& ends, const Vec3d& crossing, const CrossingEnd& from,
                    const CrossingEnd& to)
{
    const Vec3d in = HeadingOr(from.Position, crossing, ends.Heading);
    const Vec3d out = HeadingOr(crossing, to.Position, in);
    WayCrossing crossed{ .Position = crossing,
                         .Heading = in,
                         .MetresTo = ends.MetresBefore + Vec3d::Distance(from.Position, crossing),
                         .MetresFrom = Vec3d::Distance(crossing, to.Position) };
    float whole = std::min(crossed.MetresTo / kFullTurn, 1.0f);
    if (ends.IsLast)
        whole *= std::min(crossed.MetresFrom / kFullTurn, 1.0f);
    // Round the back of both ends it comes out the way it went in, so between them it turns back as well.
    const float between = std::max(1.0f - in.Dot(out), std::min(from.Turn, to.Turn));
    crossed.Loss = TurnLoss(whole * (from.Turn + std::max(0.0f, between) + to.Turn), way.Area);
    return crossed;
}

// The shortest crossing round the sides of a link, losing the least that any of them does. So one side taking over
// from another is never heard as a jump, however a sound falls off with distance.
class LeastRound
{
public:
    void Offer(const WayCrossing& crossing)
    {
        const float metres = crossing.MetresTo + crossing.MetresFrom;
        if (metres < LeastMetres)
        {
            LeastMetres = metres;
            Shortest = crossing;
        }
        LeastLoss.Decibels = std::min(LeastLoss.Decibels, crossing.Loss.Decibels);
        LeastLoss.HighDecibels = std::min(LeastLoss.HighDecibels, crossing.Loss.HighDecibels);
    }

    [[nodiscard]] WayCrossing Take() const
    {
        WayCrossing taken = Shortest;
        taken.Loss = LeastLoss;
        return taken;
    }

private:
    static constexpr float kNone = std::numeric_limits<float>::max();
    WayCrossing Shortest;
    float LeastMetres = kNone;
    AcousticLoss LeastLoss{ .Decibels = kNone, .HighDecibels = kNone };
};

// The ways an end can stand in the aperture's plane: round each side from behind, and as it is from in front.
std::span<const Side> SidesRoundTo(bool isBehind)
{
    return std::span(kSides).first(isBehind ? kSides.size() : 1);
}

WayCrossing CrossRound(const AcousticWay& way, const WayEnds& ends, bool isFromBehind, bool isToBehind)
{
    const ApertureFrame& frame = way.Frame;
    LeastRound least;
    for (const Side& in : SidesRoundTo(isFromBehind))
    {
        const CrossingEnd from = isFromBehind ? SwungRound(frame, ends.From, in) : CrossingEnd{ ends.From };
        for (const Side& out : SidesRoundTo(isToBehind))
        {
            const CrossingEnd to = isToBehind ? SwungRound(frame, ends.To, out) : CrossingEnd{ ends.To };
            for (const Side& by : kSides)
                least.Offer(CrossAt(way, ends, CrossingOn(frame, by, from.Position, to.Position), from, to));
        }
    }
    return least.Take();
}
} // namespace

float CostOf(float metres, const AcousticLoss& loss)
{
    return metres + loss.Decibels * kMetresPerDecibel;
}

WayCrossing CrossWay(const AcousticWay& way, const WayEnds& ends)
{
    const bool isFromBehind = IsBehindLink(way, ends.From, ApertureSignedDistance(way.Frame, ends.From));
    const bool isToBehind = IsBehindLink(way, ends.To, -ApertureSignedDistance(way.Frame, ends.To));
    if (!isFromBehind && !isToBehind)
    {
        const LineCrossing line = CrossingBetween(way, ends.From, ends.To);
        if (!way.Mapping || line.IsInside)
            return CrossAt(way, ends, line.Position, { ends.From }, { ends.To });
    }
    return CrossRound(way, ends, isFromBehind, isToBehind);
}
