#include <spatial/acoustic/SoundBlockerSystem.h>

#include <app/GameContexts.h>
#include <ecs/EntityOrderedMerge.h>
#include <ecs/World.h>
#include <physics/PhysicsWorld.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cmath>
#include <functional>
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
    AskForChanged();

    for (std::size_t measured = 0; measured < kMostMeasuredATick && !ToMeasure.empty(); ++measured)
    {
        Rectangle& rectangle = Rectangles[ToMeasure.front()];
        ToMeasure.pop_front();
        rectangle.IsWaiting = false;
        zones->Block(rectangle.Zone, *rectangle.Way, Measure(*zones, rectangle));
    }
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
    const auto number = [](const Rectangle& rectangle) { return rectangle.Way->Rectangle; };
    std::ranges::stable_sort(Rectangles, {}, number);
    const auto secondWays = std::ranges::unique(Rectangles, {}, number);
    Rectangles.erase(secondWays.begin(), secondWays.end());

    std::vector<BoundsTreeItem> places;
    places.reserve(Rectangles.size());
    for (const Rectangle& rectangle : Rectangles)
        places.push_back({ .Bounds = SpaceToBlock(*rectangle.Way), .Centre = rectangle.Way->Frame.Origin });
    RectanglesByPlace.Build(places);

    // What stood in one may have gone in the same tick as a zone.
    for (Rectangle& rectangle : Rectangles)
        if (rectangle.Way->Blocked != AcousticLoss{})
            AskFor(rectangle);
    Blockers.clear();
}

void SoundBlockerSystem::AskForChanged()
{
    std::vector<Blocker> next;
    next.reserve(Found.size());
    const auto removed = [&](const Blocker& before) { AskForTouched(before); };
    const auto added = [&](const Blocker& now) {
        AskForTouched(now);
        next.push_back(now);
    };
    const auto stayed = [&](const Blocker& before, const Blocker& now) {
        if (!HasMoved(before, now))
        {
            next.push_back(before);
            return;
        }
        AskForTouched(before);
        AskForTouched(now);
        next.push_back(now);
    };
    MergeByEntity<Blocker>(Blockers, Found, removed, added, stayed);
    Blockers = std::move(next);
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

void SoundBlockerSystem::AskForTouched(const Blocker& blocker)
{
    RectanglesByPlace.VisitMeeting(blocker.Bounds, [&](std::uint32_t place) {
        if (Touches(blocker, *Rectangles[place].Way))
            AskFor(Rectangles[place]);
    });
}

void SoundBlockerSystem::AskFor(Rectangle& rectangle)
{
    if (std::exchange(rectangle.IsWaiting, true))
        return;
    ToMeasure.push_back(static_cast<std::size_t>(&rectangle - Rectangles.data()));
}

AcousticLoss SoundBlockerSystem::Measure(const AcousticZones& zones, const Rectangle& rectangle)
{
    Standing.clear();
    for (const Blocker& blocker : Blockers)
        if (Touches(blocker, *rectangle.Way))
            Standing.push_back({ .Body = blocker.Body, .Decibels = blocker.Decibels });
    std::ranges::stable_sort(Standing, std::greater{}, &StandingBlocker::Decibels);
    const TriangleBvh* walls[] = { &zones.Find(rectangle.Zone)->Zone.Surfaces,
                                   &zones.Find(rectangle.Way->ToZone)->Zone.Surfaces };
    return MeasureBlockers(*rectangle.Way, walls, Standing, Queries);
}
