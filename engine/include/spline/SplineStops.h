#pragma once

#include <core/containers/ListPool.h>
#include <core/text/InlineString.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

class World;

// As long as the longest stable key.
using SplineStopName = InlineString<65>;

// A named place on a spline: where the curve passes nearest Position, which is in the spline's own frame.
struct SplineStop
{
    std::string Key;
    Vec3d Position = Vec3d::Zero();
    float WaitSeconds = 0.0f; // a follower on its own way passes by for zero

    bool operator==(const SplineStop&) const = default;
};

// Whether a spline may have it, whatever its others are called.
[[nodiscard]] bool IsUsableStop(const SplineStop& stop);

using SplineStopLists = ListPool<struct SplineStopListTag, SplineStop>;

// The stops of the spline on the same entity. docs/gameplay/splines.md, "Stops".
struct SENCHA_COMPONENT("sencha.spline_stops") SENCHA_SAVED SplineStops
{
    SplineStopLists::HandleType List{};
};

static_assert(std::is_trivially_copyable_v<SplineStops>);

template <>
struct ComponentTraits<SplineStops>
{
    static void OnAdd(SplineStops& stops, World& world, EntityId spline);
    static void OnRemove(const SplineStops& stops, World& world, EntityId spline);
};

// A stop as something on the curve meets it.
struct SplineStopPlace
{
    double Distance = 0.0; // metres along
    float Wait = 0.0f;     // seconds
};

// The stops of every spline in one World, and where each is along its curve.
class SplineStopStore
{
public:
    [[nodiscard]] const SplineStopLists& Lists() const { return Pool; }
    [[nodiscard]] SplineStopLists& Lists() { return Pool; }

    void Add(EntityId spline, SplineStops stops);
    void Remove(EntityId spline, SplineStops stops);

    // In the order of the list. They are looked up again only once the curve or a stop is another.
    [[nodiscard]] std::span<const SplineStopPlace> PlacesOf(const World& world, EntityId spline);

private:
    struct Placed
    {
        std::uint64_t Curve = 0; // SplineStore::RevisionOf
        std::vector<SplineStopPlace> Places;
    };

    SplineStopLists Pool;
    std::unordered_map<EntityId, Placed, EntityIdHash> Found;
};

// The World's, created on first use.
[[nodiscard]] SplineStopStore& SplineStopStoreOf(World& world);

[[nodiscard]] std::span<const SplineStop> SplineStopsOf(const World& world, EntityId spline);
[[nodiscard]] std::optional<std::size_t> FindSplineStop(std::span<const SplineStop> stops, std::string_view key);
void SetSplineStops(World& world, EntityId spline, std::span<const SplineStop> stops);

#if !defined(SENCHA_CODEGEN)
#  include <spline/SplineStops.sencha.h>
#endif
