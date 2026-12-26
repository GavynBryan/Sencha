#pragma once

#include <ecs/ComponentAnnotations.h>

#include <type_traits>

// Marks an entity whose Collider changes walkable space at runtime:
// docs/navigation/runtime.md, "Runtime geometry".
struct SENCHA_COMPONENT("sencha.navigation.geometry")
       SENCHA_SCHEMA("Nav Geometry")
       SENCHA_SCENE_CHUNK("NVGM")
NavigationGeometry
{
};

static_assert(std::is_empty_v<NavigationGeometry>, "NavigationGeometry is a tag");

#if !defined(SENCHA_CODEGEN)
#  include <navigation/NavigationGeometry.sencha.h>
#endif
