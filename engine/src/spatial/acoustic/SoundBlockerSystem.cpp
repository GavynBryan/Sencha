#include <spatial/acoustic/SoundBlockerSystem.h>

#include <app/GameContexts.h>
#include <ecs/EntityOrderedMerge.h>
#include <ecs/World.h>
#include <physics/PhysicsWorld.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>
#include <utility>

namespace
{
// Metres a blocker moves before the openings it is in are measured again.
constexpr float kMoved = 0.02f;
// Of half the angle turned: about one degree.
constexpr float kCosineTurned = 0.99996f;

float ReachOf(const AcousticWay& way)
{
    return way.Depth * 0.5f + kBlockerReach;
}

// Around everywhere Touches finds a blocker of the way's rectangle.
Aabb3d SpaceToBlock(const AcousticWay& way)
{
    ApertureFrame side = way.Frame;
    side.HalfExtents = side.HalfExtents + Vec2d(kMoved, kMoved);
    side.Origin = way.Frame.Origin - way.Frame.Normal * ReachOf(way);
    const Aabb3d behind = ApertureBounds(side);
    side.Origin = way.Frame.Origin + way.Frame.Normal * ReachOf(way);
    return behind.ExpandedToInclude(ApertureBounds(side));
}
// Of two that cover about as much, such as the leaves of double doors, the first: two zones that each have the
// doorway measure it a little differently and still have to name the same one.
const StandingBlocker& CoveringMost(std::span<const StandingBlocker> standing)
{
    const std::size_t most = std::ranges::max_element(standing, {}, &StandingBlocker::Strongest)->Strongest;
    return *std::ranges::find_if(standing, [most](const StandingBlocker& blocker)
                                { return blocker.Strongest * 2 >= most; });
}

// How far past the way's plane the doorway is shut: where the blocker that covers most of it stands, or, when that is
// the door of the next doorway along, where the nearest of those that cover as much does.
float WhereShut(const AcousticWay& way, std::span<const StandingBlocker> standing, const StandingBlocker& most)
{
    const float within = (way.Depth + kBlockerReach) * 0.5f;
    float nearest = most.Along();
    if (std::abs(nearest) <= within)
        return nearest;
    for (const StandingBlocker& blocker : standing)
        if (blocker.Covered * 2 >= most.Covered && std::abs(blocker.Along()) < std::abs(nearest))
            nearest = blocker.Along();
    return nearest;
}
} // namespace

void SoundBlockerSystem::PostFixed(PostFixedContext& context)
{
    Update(context.Entities);
}

void SoundBlockerSystem::Update(World& world)
{
    AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones == nullptr || !world.IsRegistered<SoundBlocker>() || !world.IsRegistered<PhysicsBodyLink>())
        return;
    FindBlockers(world);
    if (ZonesVersion != zones->Version())
        FindRectangles(*zones);
    QueueChanged();
    MeasureQueued(*zones);
}

void SoundBlockerSystem::FindBlockers(World& world)
{
    Found.clear();
    Linked.In(world).ForEachChunk([&](auto& view) {
        const auto blockers = view.template Read<SoundBlocker>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            Found.push_back({ .Entity = view.Entity(i),
                              .Body = links[i].Body,
                              .Decibels = std::fmin(std::fmax(blockers[i].Decibels, 0.0f), kMostBlocked),
                              .Rotation = Bodies->GetBodyTransform(links[i].Body).Rotation,
                              .Bounds = Bodies->GetWorldBounds(links[i].Body) });
    });
    std::ranges::sort(Found, {}, &Blocker::Entity);
}

void SoundBlockerSystem::FindRectangles(const AcousticZones& zones)
{
    ZonesVersion = zones.Version();
    ToMeasure.clear();
    Rectangles.clear();
    for (const auto& [id, loaded] : zones.All())
        for (const AcousticWays* ways : { &loaded.Ways, &loaded.Joins })
            for (const AcousticWay& way : *ways)
                Rectangles.push_back({ .Zone = id, .Way = &way });
    const auto number = [](const OpenRectangle& rectangle) { return rectangle.Way->Rectangle; };
    std::ranges::stable_sort(Rectangles, {}, number);
    const auto secondWays = std::ranges::unique(Rectangles, {}, number);
    Rectangles.erase(secondWays.begin(), secondWays.end());

    std::vector<BoundsTreeItem> places;
    places.reserve(Rectangles.size());
    for (const OpenRectangle& rectangle : Rectangles)
        places.push_back({ .Bounds = SpaceToBlock(*rectangle.Way), .Centre = rectangle.Way->Frame.Origin });
    RectanglesByPlace.Build(places);

    // What stood in one may have gone in the same tick as a zone.
    for (OpenRectangle& rectangle : Rectangles)
        if (rectangle.Way->BlockedLoss != AcousticLoss{})
            Queue(rectangle);
    Blockers.clear();
}

void SoundBlockerSystem::QueueChanged()
{
    Next.clear();
    const auto removed = [&](const Blocker& before) { QueueTouched(before); };
    const auto added = [&](const Blocker& now) {
        QueueTouched(now);
        Next.push_back(now);
    };
    const auto stayed = [&](const Blocker& before, const Blocker& now) {
        if (!HasMoved(before, now))
        {
            Next.push_back(before);
            return;
        }
        QueueTouched(before);
        QueueTouched(now);
        Next.push_back(now);
    };
    MergeByEntity<Blocker>(Blockers, Found, removed, added, stayed);
    std::swap(Blockers, Next);
}

bool SoundBlockerSystem::HasMoved(const Blocker& before, const Blocker& now)
{
    return before.Body != now.Body || before.Decibels != now.Decibels
        || Vec3d::Distance(before.Bounds.Min, now.Bounds.Min) > kMoved
        || Vec3d::Distance(before.Bounds.Max, now.Bounds.Max) > kMoved
        || std::abs(before.Rotation.Dot(now.Rotation)) < kCosineTurned;
}

bool SoundBlockerSystem::Touches(const Blocker& blocker, const AcousticWay& way)
{
    return BoxTouchesAperture(way.Frame, blocker.Bounds, ReachOf(way), kMoved);
}

void SoundBlockerSystem::QueueTouched(const Blocker& blocker)
{
    RectanglesByPlace.VisitMeeting(blocker.Bounds, [&](std::uint32_t place) {
        if (Touches(blocker, *Rectangles[place].Way))
            Queue(Rectangles[place]);
    });
}

void SoundBlockerSystem::Queue(OpenRectangle& rectangle)
{
    if (std::exchange(rectangle.IsWaiting, true))
        return;
    ToMeasure.push_back(static_cast<std::size_t>(&rectangle - Rectangles.data()));
}

void SoundBlockerSystem::MeasureQueued(AcousticZones& zones)
{
    std::size_t left = kMostMeasuredATick;
    while (!ToMeasure.empty())
    {
        OpenRectangle& rectangle = Rectangles[ToMeasure.front()];
        const std::size_t takes = rectangle.OpenPlaces ? 1 : kFirstMeasureCounts;
        if (takes > left)
            return;
        left -= takes;
        ToMeasure.pop_front();
        rectangle.IsWaiting = false;
        Measure(zones, rectangle);
    }
}

void SoundBlockerSystem::Measure(AcousticZones& zones, OpenRectangle& rectangle)
{
    Standing.clear();
    for (const Blocker& blocker : Blockers)
        if (blocker.Decibels > 0.0f && Touches(blocker, *rectangle.Way))
            Standing.push_back({ .Entity = blocker.Entity, .Body = blocker.Body, .Decibels = blocker.Decibels });
    if (Standing.empty())
    {
        zones.Block(rectangle.Zone, *rectangle.Way, {}, {});
        return;
    }
    std::ranges::stable_sort(Standing, std::greater{}, &StandingBlocker::Decibels);
    if (!rectangle.OpenPlaces)
        rectangle.OpenPlaces =
            FindOpenPlaces(*rectangle.Way, zones.Find(rectangle.Zone)->Zone, zones.Find(rectangle.Way->ToZone)->Zone);
    const AcousticLoss loss = MeasureBlockers(*rectangle.Way, *rectangle.OpenPlaces, Standing, Queries);
    const StandingBlocker& most = CoveringMost(Standing);
    zones.Block(rectangle.Zone, *rectangle.Way, loss, most.Entity, WhereShut(*rectangle.Way, Standing, most));
}
