#include <spatial/acoustic/AcousticQuery.h>

#include <algorithm>
#include <iterator>

namespace
{
// Metres at each end of the line where nothing counts as in the way: a sound made against a wall or
// on a floor is on the side it is heard from.
constexpr float kAgainstSurface = 0.05f;
// What going round something loses at the least, as behind a pillar: nearly this much behind metres of
// solid, and half of it behind kHalfBehind. Estimates nobody has listened to.
constexpr AcousticLoss kBehindSomething{ .Decibels = 6.0f, .HighDecibels = 14.0f };
constexpr float kHalfBehind = 0.5f;

AcousticRoute StraightLine(const Vec3d& from, const Vec3d& to, const AcousticLoss& loss)
{
    return { .Metres = Vec3d::Distance(from, to), .Loss = loss, .FirstPoint = to, .LastPoint = from };
}

float MetresOfSolid(std::span<const SolidSpan> spans)
{
    float metres = 0.0f;
    for (const SolidSpan& span : spans)
        metres += span.Leave - span.Enter;
    return metres;
}

AcousticLoss BehindLoss(std::span<const SolidSpan> spans)
{
    const float metres = MetresOfSolid(spans);
    const float share = metres / (metres + kHalfBehind);
    return { .Decibels = kBehindSomething.Decibels * share, .HighDecibels = kBehindSomething.HighDecibels * share };
}

// Off the wall an aperture lies in, which can be where a volume ends.
Vec3d MovedToward(const Vec3d& position, const Vec3d& toward)
{
    const float metres = Vec3d::Distance(position, toward);
    return Vec3d::Lerp(position, toward, kAgainstSurface / std::max(metres, kAgainstSurface));
}

AcousticLoss AtLeast(const AcousticLoss& loss, const AcousticLoss& least)
{
    return { .Decibels = std::max(loss.Decibels, least.Decibels),
             .HighDecibels = std::max(loss.HighDecibels, least.HighDecibels) };
}
} // namespace

std::span<const AcousticArrival> AcousticQuery::Ask(const Vec3d& other, const AcousticMaterials& materials)
{
    Walk.FollowZones();
    Arrivals.clear();
    FindSolids(other);
    FindCrossedRectangles(other);
    const AcousticLoss loss = LossThroughSolid(SolidLossDecibels(Line.Spans, materials)) + LossOfCrossed();
    const bool isClear = Line.Spans.empty() && CrossedRectangles.empty();
    const AcousticArrivalKind kind = isClear ? AcousticArrivalKind::Direct : AcousticArrivalKind::Through;
    Arrivals.push_back({ .Kind = kind, .Route = StraightLine(Walk.Position(), other, loss) });
    if (kind == AcousticArrivalKind::Through || Walk.PassesLinks())
        AskAround(other);
    ApplyEdgeLosses(other);
    return Arrivals;
}

// Every way between the inside of a volume and its outside crosses its edge, but for one through a world link.
void AcousticQuery::ApplyEdgeLosses(const Vec3d& other)
{
    const float decibels = Walk.WalkedZones().Volumes.DecibelsBetween(Walk.Position(), other);
    for (AcousticArrival& arrival : Arrivals)
    {
        const float crossed = arrival.Route.PassesLink ? EdgeDecibelsByLink(arrival.Route, other) : decibels;
        arrival.Route.Loss = AtLeast(arrival.Route.Loss + LossThroughSolid(crossed), {});
    }
}

float AcousticQuery::EdgeDecibelsByLink(const AcousticRoute& route, const Vec3d& other) const
{
    const AcousticVolumes& volumes = Walk.WalkedZones().Volumes;
    float decibels = 0.0f;
    Vec3d from = Walk.Position();
    for (const AcousticTurn& turn : Walk.TurnsOf(route))
    {
        if (!turn.LinkExitNormal)
            continue;
        decibels += volumes.DecibelsBetween(from, MovedToward(turn.Position, from));
        from = turn.ContinuesFrom + *turn.LinkExitNormal * kAgainstSurface;
    }
    return decibels + volumes.DecibelsBetween(from, other);
}

void AcousticQuery::FindSolids(const Vec3d& other)
{
    Line.Clear();
    const Vec3d& here = Walk.Position();
    const float metres = Vec3d::Distance(here, other);
    if (metres <= 2.0f * kAgainstSurface)
        return;
    const Vec3d inset = (other - here) * (kAgainstSurface / metres);
    for (const auto& [id, loaded] : Walk.WalkedZones().All())
        AppendSolidCrossings(loaded.Zone, loaded.SurfaceTags, here + inset, other - inset, Line);
    PairSolidCrossings(Line);
    for (SolidSpan& span : Line.Spans)
        span = { span.Enter + kAgainstSurface, span.Leave + kAgainstSurface, span.Surface };
}

void AcousticQuery::FindCrossedRectangles(const Vec3d& other)
{
    CrossedRectangles.clear();
    std::ranges::copy_if(Walk.WalkedZones().BlockedRectangles(), std::back_inserter(CrossedRectangles),
                         [&](const BlockedRectangle& blocked)
                         { return blocked.StandsBetween(Walk.Position(), other); });
    std::ranges::sort(CrossedRectangles, {}, &BlockedRectangle::Blocker);
}

// One door can stand in several of them, and takes the most it was measured to in any.
AcousticLoss AcousticQuery::LossOfCrossed() const
{
    const auto decibels = [](const BlockedRectangle& crossed) { return crossed.Loss.Decibels; };
    AcousticLoss loss;
    for (auto first = CrossedRectangles.begin(); first != CrossedRectangles.end();)
    {
        const auto last = std::ranges::upper_bound(first, CrossedRectangles.end(), first->Blocker, {},
                                                   &BlockedRectangle::Blocker);
        loss = loss + std::ranges::max_element(first, last, {}, decibels)->Loss;
        first = last;
    }
    return loss;
}

bool AcousticQuery::GoesPastWhereCrossed(const AcousticRoute& route, EntityId blocker) const
{
    const std::span<const AcousticTurn> turns = Walk.TurnsOf(route);
    return std::ranges::any_of(CrossedRectangles, [&](const BlockedRectangle& crossed) {
        return crossed.Blocker == blocker
            && std::ranges::find(turns, crossed.Rectangle, &AcousticTurn::Rectangle) != turns.end();
    });
}

// With nothing solid on the straight line, what goes past every blocker where the line does has come along it. What
// leaves one out, or passes it where it covers less, has found a way round.
bool AcousticQuery::IsAlongLine(const AcousticRoute& route) const
{
    return Line.Spans.empty() && std::ranges::all_of(CrossedRectangles, [&](const BlockedRectangle& crossed)
                                                     { return GoesPastWhereCrossed(route, crossed.Blocker); });
}

void AcousticQuery::AskAround(const Vec3d& other)
{
    const AcousticLoss behind = BehindLoss(Line.Spans);
    const bool isClear = Arrivals.front().Kind == AcousticArrivalKind::Direct;
    Walk.FindPlaces(other, Places);
    const bool isInOnePlace = std::ranges::find_first_of(Places, Walk.Places()) != Places.end();
    if (isInOnePlace && !isClear)
        Arrivals.push_back({ .Kind = AcousticArrivalKind::Around,
                             .Route = StraightLine(Walk.Position(), other, behind) });
    for (AcousticRoute route : Walk.RoutesTo(other, Places))
    {
        if (!route.PassesLink)
        {
            if (isInOnePlace || IsAlongLine(route))
                continue;
            route.Loss = AtLeast(route.Loss, behind);
        }
        Arrivals.push_back({ .Kind = AcousticArrivalKind::Around, .Route = route });
    }
}
