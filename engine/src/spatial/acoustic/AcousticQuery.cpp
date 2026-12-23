#include <spatial/acoustic/AcousticQuery.h>

#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>

namespace
{
// Metres at each end of the line where nothing counts as in the way: a sound made against a wall or
// on a floor is on the side it is heard from.
constexpr float kAgainstSurface = 0.05f;
// Solids stop the highs more than the rest.
constexpr float kHighsThroughSolid = 1.5f;
// What going round something in the same room loses at most, as behind a pillar, and the metres of
// solid that take half of it. Estimates nobody has listened to.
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
} // namespace

std::span<const AcousticArrival> AcousticQuery::Ask(const Vec3d& other, std::span<const SolidLoss> losses)
{
    Arrivals.clear();
    FindSolids(other);
    const float through = SolidLossDecibels(Line.Spans, losses);
    const AcousticLoss loss{ .Decibels = through, .HighDecibels = through * kHighsThroughSolid };
    const AcousticArrivalKind kind = Line.Spans.empty() ? AcousticArrivalKind::Direct : AcousticArrivalKind::Through;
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
}

void AcousticQuery::AskAround(const Vec3d& other)
{
    Walk.FindPlaces(other, Places);
    const std::span<const AcousticPlace> here = Walk.Places();
    if (std::ranges::find_first_of(Places, here) != Places.end())
    {
        const float solid = MetresOfSolid(Line.Spans);
        const float behind = solid / (solid + kHalfBehind);
        Arrivals.push_back({ .Kind = AcousticArrivalKind::Around,
                             .Route = StraightLine(Walk.Position(), other,
                                                   { .Decibels = kBehindSomething.Decibels * behind,
                                                     .HighDecibels = kBehindSomething.HighDecibels * behind }) });
        return;
    }
    for (const AcousticRoute& route : Walk.RoutesTo(other, Places))
        Arrivals.push_back({ .Kind = AcousticArrivalKind::Around, .Route = route });
}
