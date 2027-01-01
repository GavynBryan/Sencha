#include <spline/SplineStops.h>

#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <spline/Spline.h>

#include <algorithm>
#include <cassert>

bool IsUsableStop(const SplineStop& stop)
{
    return IsValidStableKey(stop.Key) && IsWithinReach(SplineKnot{ .Position = stop.Position }) && stop.WaitSeconds >= 0.0f
        && stop.WaitSeconds <= kSplineKnotReach;
}

void SplineStopStore::Add(EntityId spline, SplineStops stops)
{
    Pool.Retain(stops.List);
    Found.erase(spline);
}

void SplineStopStore::Remove(EntityId spline, SplineStops stops)
{
    Found.erase(spline);
    Pool.Release(stops.List);
}

std::span<const SplineStopPlace> SplineStopStore::PlacesOf(const World& world, EntityId spline)
{
    const SplineStore* splines = world.TryGetResource<SplineStore>();
    const std::span<const SplineStop> stops = SplineStopsOf(world, spline);
    const std::uint64_t revision = splines != nullptr ? splines->RevisionOf(spline) : 0;
    if (stops.empty() || revision == 0)
        return {};
    Placed& placed = Found[spline];
    if (placed.Curve != revision)
    {
        const CubicSpline& curve = *splines->CurveOf(spline);
        placed.Curve = revision;
        placed.Places.clear();
        for (const SplineStop& stop : stops)
            placed.Places.push_back({ .Distance = curve.DistanceNearest(stop.Position), .Wait = stop.WaitSeconds });
    }
    return placed.Places;
}

SplineStopStore& SplineStopStoreOf(World& world)
{
    return world.EnsureResource<SplineStopStore>();
}

void ComponentTraits<SplineStops>::OnAdd(SplineStops& stops, World& world, EntityId spline)
{
    SplineStopStoreOf(world).Add(spline, stops);
}

void ComponentTraits<SplineStops>::OnRemove(const SplineStops& stops, World& world, EntityId spline)
{
    if (SplineStopStore* store = world.TryGetResource<SplineStopStore>())
        store->Remove(spline, stops);
}

std::span<const SplineStop> SplineStopsOf(const World& world, EntityId spline)
{
    const SplineStops* stops = world.IsAlive(spline) ? world.TryGetIfRegistered<SplineStops>(spline) : nullptr;
    const SplineStopStore* store = world.TryGetResource<SplineStopStore>();
    return stops != nullptr && store != nullptr ? store->Lists().Read(stops->List) : std::span<const SplineStop>{};
}

std::optional<std::size_t> FindSplineStop(std::span<const SplineStop> stops, std::string_view key)
{
    const auto found = std::ranges::find(stops, key, &SplineStop::Key);
    return found != stops.end() ? std::optional(static_cast<std::size_t>(found - stops.begin())) : std::nullopt;
}

void SetSplineStops(World& world, EntityId spline, std::span<const SplineStop> stops)
{
    assert(std::ranges::all_of(stops, IsUsableStop));
    const SplineStops made{ .List = SplineStopStoreOf(world).Lists().Make(stops) };
    if (world.HasComponent<SplineStops>(spline))
        world.ReplaceComponent<SplineStops>(spline, made);
    else
        world.AddComponent<SplineStops>(spline, made);
}
