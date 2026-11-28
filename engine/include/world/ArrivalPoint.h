#pragma once

#include <core/identity/Id.h>
#include <core/text/InlineString.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <optional>
#include <string_view>

class World;

// A named place in a level where a body arrives: docs/gameplay/game-module.md, "Arrivals".
struct SENCHA_COMPONENT("sencha.arrival_point")
       SENCHA_SCHEMA("ArrivalPoint")
       SENCHA_SCENE_CHUNK("ARVP")
       SENCHA_PLACEABLE("Arrival Point")
       SENCHA_PLACE_ICON("flag")
ArrivalPoint
{
    SENCHA_FIELD("name")
    SENCHA_TOOLTIP("What a level change names to bring a body here.")
    InlineString<64> Name;
};

struct ArrivalPointPlace
{
    EntityId Entity;
    // Where a body arriving here stands: the arrival point's position and facing in the world, unscaled.
    Transform3f Place = Transform3f::Identity();
};

// The loaded arrival point of that name; of two, the one with the lowest persistent id.
[[nodiscard]] std::optional<ArrivalPointPlace> FindArrivalPoint(const World& world, std::string_view name);
// The loaded arrival point with that persistent id.
[[nodiscard]] std::optional<ArrivalPointPlace> FindArrivalPoint(const World& world, PersistentEntityId id);
// The entity's own arrival point, else the only one its placed scene authors.
[[nodiscard]] std::optional<ArrivalPointPlace> FindArrivalPointOf(const World& world, EntityId entity);

#if !defined(SENCHA_CODEGEN)
#  include <world/ArrivalPoint.sencha.h>
#endif
