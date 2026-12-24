#include <spatial/acoustic/AcousticWalk.h>

#include "WayCrossing.h"

#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cassert>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

namespace
{
constexpr std::uint32_t kNoOpening = UINT32_MAX;

std::optional<Vec3d> LinkExitNormalOf(const AcousticWay& way)
{
    return way.Mapping ? std::optional(way.Mapping->Rotation.RotateVector(way.Frame.Normal)) : std::nullopt;
}
} // namespace

void AcousticWalk::StandAt(const AcousticZones& zones, const Vec3d& position, float mostMetres)
{
    const float goes = std::min(mostMetres, kMostMetres);
    const bool stale = IsStale(zones, position, goes);
    Standing = position;
    if (!stale)
        return;
    Zones = &zones;
    ZonesVersion = zones.Version();
    BlockingVersion = zones.BlockingVersion();
    WalkedFrom = position;
    WalksMetres = goes;
    NumberPlaces();
    FindPlaces(position, Roots);
    WalkOut();
}

void AcousticWalk::FollowZones()
{
    assert(Zones != nullptr);
    if (!KnowsEveryOpening())
        StandAt(*Zones, Standing, WalksMetres);
}

bool AcousticWalk::HasEveryZone() const
{
    return ZonesVersion == Zones->Version();
}

bool AcousticWalk::KnowsEveryOpening() const
{
    return HasEveryZone() && BlockingVersion == Zones->BlockingVersion();
}

bool AcousticWalk::IsStale(const AcousticZones& zones, const Vec3d& position, float mostMetres)
{
    if (Zones != &zones || !KnowsEveryOpening() || mostMetres != WalksMetres || Vec3d::Distance(position, WalkedFrom) > kStride)
        return true;
    FindPlaces(position, PlacesNow);
    return PlacesNow != Roots;
}

void AcousticWalk::NumberPlaces()
{
    Slots.clear();
    AcousticPlace places = 0;
    std::uint32_t ways = 0;
    for (const auto& [id, loaded] : Zones->All())
    {
        Slots.push_back({ .Id = id, .Loaded = &loaded, .FirstPlace = places, .FirstWay = ways });
        places += static_cast<AcousticPlace>(loaded.Zone.Nodes.size());
        ways += static_cast<std::uint32_t>(loaded.Ways.size() + loaded.Joins.size());
    }
    LegsTo.assign(places, kNoAcousticLeg);
    std::array<std::uint32_t, kMostRoutes> none;
    none.fill(kNoOpening);
    FirstOpeningsBy.assign(ways, none);
}

void AcousticWalk::FindPlaces(const Vec3d& position, std::vector<AcousticPlace>& places) const
{
    assert(HasEveryZone());
    places.clear();
    for (const ZoneInWalk& zone : Slots)
    {
        const std::uint32_t node = FindAcousticNode(zone.Loaded->Zone, position);
        if (node == kNoAcousticNode)
            continue;
        const AcousticPlace place = OnItsSideOfBlockers(position, zone.FirstPlace + node);
        if (std::ranges::find(places, place) == places.end())
            places.push_back(place);
    }
    if (places.empty())
        FindPlaceBeside(position, places);
}

AcousticPlace AcousticWalk::PlaceOf(ZoneId zone, std::uint32_t node) const
{
    return std::ranges::lower_bound(Slots, zone, {}, &ZoneInWalk::Id)->FirstPlace + node;
}

// Two nodes meet somewhere in the wall between them. Who stands in a doorway with a shut door is in the one on
// their side of the door.
AcousticPlace AcousticWalk::OnItsSideOfBlockers(const Vec3d& position, AcousticPlace place) const
{
    for (const BlockedRectangle& blocked : Zones->BlockedRectangles())
    {
        if (!blocked.IsBeside(position))
            continue;
        const AcousticPlace from = PlaceOf(blocked.Zone, blocked.From);
        const AcousticPlace to = PlaceOf(blocked.ToZone, blocked.To);
        if (place == from || place == to)
            return blocked.IsBefore(position) ? from : to;
    }
    return place;
}

void AcousticWalk::FindPlaceBeside(const Vec3d& position, std::vector<AcousticPlace>& places) const
{
    float nearest = std::numeric_limits<float>::max();
    for (const ZoneInWalk& zone : Slots)
    {
        const AcousticAirPoint air = FindNearestAir(zone.Loaded->Zone, position);
        const float distance = Vec3d::SqrDistance(position, air.Position);
        if (air.Node == kNoAcousticNode || distance >= nearest)
            continue;
        nearest = distance;
        places.assign(1, zone.FirstPlace + air.Node);
    }
}

template <typename Visit>
void AcousticWalk::VisitWaysOut(AcousticPlace place, const Visit& visit) const
{
    const ZoneInWalk& zone = *std::prev(std::ranges::upper_bound(Slots, place, {}, &ZoneInWalk::FirstPlace));
    const std::uint32_t node = place - zone.FirstPlace;
    const AcousticWays& ways = zone.Loaded->Ways;
    for (const AcousticWay& way : WaysFrom(ways, node))
        visit(way, zone.FirstWay + static_cast<std::uint32_t>(&way - ways.data()), zone.FirstPlace + way.To);
    const AcousticWays& joins = zone.Loaded->Joins;
    const std::uint32_t firstJoin = zone.FirstWay + static_cast<std::uint32_t>(ways.size());
    for (const AcousticWay& way : WaysFrom(joins, node))
    {
        visit(way, firstJoin + static_cast<std::uint32_t>(&way - joins.data()), PlaceOf(way.ToZone, way.To));
    }
}

bool AcousticWalk::IsLater(const Candidate& a, const Candidate& b)
{
    return std::pair(a.Cost, a.Leg) > std::pair(b.Cost, b.Leg);
}

void AcousticWalk::WalkOut()
{
    Legs.clear();
    LinkExits.clear();
    Queue.clear();
    PlacesReached = 0;
    Stopped = Reach::Everywhere;
    for (const AcousticPlace root : Roots)
        SetOut(root);
    while (!Queue.empty())
    {
        std::ranges::pop_heap(Queue, IsLater);
        const std::uint32_t leg = Queue.back().Leg;
        Queue.pop_back();
        if (LegsTo[Legs[leg].To] == kNoAcousticLeg && PlacesReached == kMostNodes)
        {
            Stopped = Reach::MostNodes;
            return;
        }
        if (!Settle(leg))
            continue;
        NoteLinkExit(Legs[leg]);
        GoOn(leg);
    }
}

void AcousticWalk::NoteLinkExit(const Leg& leg)
{
    if (!leg.Way->Mapping)
        return;
    const Vec3d& start = leg.Start.Position;
    LinkExits.push_back({ .Frame = CarriedAperture(*leg.Way->Mapping, leg.Way->Frame),
                          .Metres = leg.Start.Metres
                              + Vec3d::Distance(start, NearestPointInAperture(leg.Way->Frame, start)) });
}

float AcousticWalk::LeastMetresByLinkTo(const Vec3d& position) const
{
    float least = std::numeric_limits<float>::infinity();
    for (const LinkExit& exit : LinkExits)
        least = std::min(least, exit.Metres + Vec3d::Distance(NearestPointInAperture(exit.Frame, position), position));
    return least;
}

void AcousticWalk::SetOut(AcousticPlace root)
{
    std::uint32_t opening = kNoOpening;
    std::uint32_t firstWay = 0;
    VisitWaysOut(root, [&](const AcousticWay& way, std::uint32_t number, AcousticPlace to)
    {
        if (way.Opening != opening)
            firstWay = number;
        opening = way.Opening;
        Offer({ .Way = &way,
                .WayNumber = number,
                .FirstOpening = firstWay,
                .To = to,
                .PassesLink = way.Mapping.has_value(),
                .Start = { .Position = WalkedFrom } });
    });
}

void AcousticWalk::GoOn(std::uint32_t index)
{
    // Offer adds to Legs, so nothing may point into it.
    const Leg through = Legs[index];
    VisitWaysOut(through.To, [&](const AcousticWay& way, std::uint32_t number, AcousticPlace to)
    {
        if (way.Opening == through.Way->Opening)
            return;
        const Vec3d toward = NearestPointInAperture(way.Frame, SeenFromBeyond(*through.Way, through.Start.Position));
        Offer({ .Way = &way,
                .WayNumber = number,
                .Before = index,
                .FirstOpening = through.FirstOpening,
                .To = to,
                .PassesLink = through.PassesLink || way.Mapping.has_value(),
                .Start = PassThrough(*through.Way, through.Start, toward, Next::Opening) });
    });
}

void AcousticWalk::Offer(const Leg& leg)
{
    const auto& firstOpenings = FirstOpeningsBy[leg.WayNumber];
    if (firstOpenings.back() != kNoOpening
        || std::ranges::find(firstOpenings, leg.FirstOpening) != firstOpenings.end()
        || (!leg.PassesLink && std::ranges::find(Roots, leg.To) != Roots.end()))
        return;
    const Vec3d& start = leg.Start.Position;
    const float metres = leg.Start.Metres + Vec3d::Distance(start, NearestPointInAperture(leg.Way->Frame, start));
    if (metres > WalksMetres)
    {
        Stopped = Reach::MostMetres;
        return;
    }
    Queue.push_back({ .Cost = CostOf(metres, leg.Start.Loss), .Leg = static_cast<std::uint32_t>(Legs.size()) });
    std::ranges::push_heap(Queue, IsLater);
    Legs.push_back(leg);
}

bool AcousticWalk::Settle(std::uint32_t index)
{
    Leg& leg = Legs[index];
    for (std::uint32_t& firstOpening : FirstOpeningsBy[leg.WayNumber])
    {
        if (firstOpening == leg.FirstOpening)
            return false;
        if (firstOpening != kNoOpening)
            continue;
        firstOpening = leg.FirstOpening;
        PlacesReached += LegsTo[leg.To] == kNoAcousticLeg ? 1u : 0u;
        leg.NextTo = LegsTo[leg.To];
        LegsTo[leg.To] = index;
        return true;
    }
    return false;
}

AcousticWalk::Passage AcousticWalk::PassThrough(const AcousticWay& way, const Passage& start, const Vec3d& toward,
                                                Next next)
{
    // All as seen from before the way, up to the last step.
    const Vec3d end = SeenFromBefore(way, toward);
    const WayCrossing crossing = CrossWay(way, { .From = start.Position,
                                                 .To = end,
                                                 .Heading = start.Heading,
                                                 .MetresBefore = start.Metres,
                                                 .IsLast = next == Next::End });
    // Metres are counted on from Position in a straight line, which between two who are behind a link is not all of it.
    const float straightOn = Vec3d::Distance(crossing.Position, end);
    Passage passed{ .Position = crossing.Position,
                    .Heading = crossing.Heading,
                    .Metres = crossing.MetresTo + (crossing.MetresFrom - straightOn),
                    .Loss = start.Loss + crossing.Loss + way.BlockedLoss };
    if (way.Mapping)
    {
        passed.Position = way.Mapping->TransformPoint(passed.Position);
        passed.Heading = way.Mapping->Rotation.RotateVector(passed.Heading);
    }
    return passed;
}

void AcousticWalk::FindNearest(const Vec3d& position, std::span<const AcousticPlace> places)
{
    Nearest.clear();
    for (const AcousticPlace place : places)
        for (std::uint32_t leg = LegsTo[place]; leg != kNoAcousticLeg; leg = Legs[leg].NextTo)
        {
            const Passage passed = PassThrough(*Legs[leg].Way, Legs[leg].Start, position, Next::End);
            const float metres = passed.Metres + Vec3d::Distance(passed.Position, position);
            const Candidate found{ .Cost = CostOf(metres, passed.Loss), .Leg = leg };
            const auto kept = std::ranges::find(Nearest, Legs[leg].FirstOpening,
                                                [this](const Candidate& other) { return Legs[other.Leg].FirstOpening; });
            if (kept == Nearest.end())
                Nearest.push_back(found);
            else if (IsLater(*kept, found))
                *kept = found;
        }
}

AcousticRoute AcousticWalk::Trace(std::uint32_t lastLeg, const Vec3d& position)
{
    Chain.clear();
    for (std::uint32_t leg = lastLeg; leg != kNoAcousticLeg; leg = Legs[leg].Before)
        Chain.push_back(leg);
    std::ranges::reverse(Chain);

    const std::size_t firstTurn = Turns.size();
    Passage at{ .Position = Standing };
    for (std::size_t i = 0; i < Chain.size(); ++i)
    {
        const AcousticWay& way = *Legs[Chain[i]].Way;
        const bool ends = i + 1 == Chain.size();
        const Vec3d toward =
            ends ? position : NearestPointInAperture(Legs[Chain[i + 1]].Way->Frame, SeenFromBeyond(way, at.Position));
        const Passage passed = PassThrough(way, at, toward, ends ? Next::End : Next::Opening);
        Turns.push_back({ .Position = SeenFromBefore(way, passed.Position),
                          .ContinuesFrom = passed.Position,
                          .LinkExitNormal = LinkExitNormalOf(way),
                          .Loss = passed.Loss - at.Loss,
                          .Area = way.Area,
                          .Rectangle = way.Rectangle });
        at = passed;
    }
    return { .Metres = at.Metres + Vec3d::Distance(at.Position, position),
             .Loss = at.Loss,
             .FirstPoint = Turns[firstTurn].Position,
             .LastPoint = at.Position,
             .FirstTurn = static_cast<std::uint32_t>(firstTurn),
             .TurnCount = static_cast<std::uint32_t>(Chain.size()),
             .PassesLink = Legs[lastLeg].PassesLink };
}

std::span<const AcousticRoute> AcousticWalk::RoutesTo(const Vec3d& position, std::span<const AcousticPlace> places)
{
    assert(HasEveryZone());
    Routes.clear();
    Turns.clear();
    FindNearest(position, places);
    for (const Candidate& nearest : Nearest)
        Routes.push_back(Trace(nearest.Leg, position));
    std::ranges::stable_sort(Routes, {}, [](const AcousticRoute& route) { return CostOf(route.Metres, route.Loss); });
    Routes.resize(std::min(Routes.size(), kMostRoutes));
    return Routes;
}

std::span<const AcousticTurn> AcousticWalk::TurnsOf(const AcousticRoute& route) const
{
    return std::span(Turns).subspan(route.FirstTurn, route.TurnCount);
}
