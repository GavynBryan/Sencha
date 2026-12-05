#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>

#include <type_traits>

// Lets a character change zone through a dock or a link: docs/zone/membership.md,
// "Who may cross". A character without it is held on its side of the plane.
struct SENCHA_COMPONENT("sencha.crosses_zones")
       SENCHA_SCHEMA("CrossesZones")
       SENCHA_SCENE_CHUNK("XZON")
CrossesZones
{
};

static_assert(std::is_empty_v<CrossesZones>, "CrossesZones is a tag: presence is its whole meaning");

class World;

// CrossesZones, or a ZoneHunt, which implies it.
[[nodiscard]] bool MayCrossZones(const World& world, EntityId entity);

#if !defined(SENCHA_CODEGEN)
#  include <zone/CrossesZones.sencha.h>
#endif
