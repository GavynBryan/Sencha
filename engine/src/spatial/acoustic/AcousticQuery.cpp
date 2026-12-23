#include <spatial/acoustic/AcousticQuery.h>

#include <algorithm>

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

AcousticLoss AtLeast(const AcousticLoss& loss, const AcousticLoss& least)
{
    return { .Decibels = std::max(loss.Decibels, least.Decibels),
             .HighDecibels = std::max(loss.HighDecibels, least.HighDecibels) };
}
} // namespace

std::span<const AcousticArrival> AcousticQuery::Ask(const Vec3d& other, std::span<const SolidLoss> losses)
{
    Walk.FollowZones();
    Arrivals.clear();
    FindSolids(other);
    FindCrossedRectangles(other);
    AcousticLoss loss = LossThroughSolid(SolidLossDecibels(Line.Spans, losses));
    for (const BlockedRectangle& crossed : CrossedRectangles)
        loss = loss + crossed.Loss;
    const bool isClear = Line.Spans.empty() && CrossedRectangles.empty();
    const AcousticArrivalKind kind = isClear ? AcousticArrivalKind::Direct : AcousticArrivalKind::Through;
    Arrivals.push_back({ .Kind = kind, .Route = StraightLine(Walk.Position(), other, loss) });
    if (kind == AcousticArrivalKind::Through)
        AskAround(other);
    return Arrivals;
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
    for (const BlockedRectangle& blocked : Walk.WalkedZones().BlockedRectangles())
    {
        if (!CrossAperture(blocked.Frame, Walk.Position(), other))
            continue;
        const auto same = std::ranges::find(CrossedRectangles, blocked.Strongest, &BlockedRectangle::Strongest);
        if (same == CrossedRectangles.end())
            CrossedRectangles.push_back(blocked);
        else if (blocked.Loss.Decibels > same->Loss.Decibels)
            *same = blocked;
    }
}

bool AcousticQuery::GoesPast(const AcousticRoute& route, EntityId blocker) const
{
    return std::ranges::any_of(Walk.WalkedZones().BlockedRectangles(), [&](const BlockedRectangle& blocked) {
        return blocked.Strongest == blocker
            && std::ranges::find(Walk.TurnsOf(route), blocked.Rectangle, &AcousticTurn::Rectangle)
                   != Walk.TurnsOf(route).end();
    });
}

// With nothing solid on the straight line, what goes past every blocker the line does has come along it. What leaves
// one of them out has found a way round.
bool AcousticQuery::IsAlongLine(const AcousticRoute& route) const
{
    return Line.Spans.empty() && std::ranges::all_of(CrossedRectangles, [&](const BlockedRectangle& crossed)
                                                     { return GoesPast(route, crossed.Strongest); });
}

void AcousticQuery::AskAround(const Vec3d& other)
{
    const AcousticLoss behind = BehindLoss(Line.Spans);
    Walk.FindPlaces(other, Places);
    if (std::ranges::find_first_of(Places, Walk.Places()) != Places.end())
    {
        Arrivals.push_back({ .Kind = AcousticArrivalKind::Around,
                             .Route = StraightLine(Walk.Position(), other, behind) });
        return;
    }
    for (AcousticRoute route : Walk.RoutesTo(other, Places))
    {
        route.Loss = AtLeast(route.Loss, behind);
        if (!IsAlongLine(route))
            Arrivals.push_back({ .Kind = AcousticArrivalKind::Around, .Route = route });
    }
}
