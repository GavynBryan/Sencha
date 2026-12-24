#pragma once

#include <core/identity/Id.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/GravityFrame.h>

#include <optional>
#include <type_traits>

class World;

struct SENCHA_COMPONENT("sencha.arrival_point")
       SENCHA_SCHEMA("ArrivalPoint")
       SENCHA_SCENE_CHUNK("ARVP")
       SENCHA_PLACEABLE("Arrival Point")
       SENCHA_PLACE_ICON("flag")
ArrivalPoint
{
};

static_assert(std::is_empty_v<ArrivalPoint>, "ArrivalPoint is a tag: where it stands is its whole meaning");

struct ArrivalPointPlace
{
    EntityId Entity;
    // World-space position and facing, scale dropped.
    Transform3f Place = Transform3f::Identity();
    // Which way is down for a body put there: the World's, unless the point carries a frame of its own.
    GravityFrame Frame{};
};

[[nodiscard]] std::optional<ArrivalPointPlace> FindArrivalPoint(const World& world, PersistentEntityId id);
// The entity's own arrival point, else the only one its placed scene authors.
[[nodiscard]] std::optional<ArrivalPointPlace> FindArrivalPointOf(const World& world, EntityId entity);

#if !defined(SENCHA_CODEGEN)
#  include <world/ArrivalPoint.sencha.h>
#endif
