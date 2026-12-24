#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <render/LightSelection.h>
#include <zone/ZoneId.h>

#include <cstdint>
#include <span>

// How far a picture of a room sees, in metres.
inline constexpr float kReflectionReach = 200.0f;

struct ReflectedLight
{
    ForwardLightCandidate Light;
    // Stays set once the light has had one: a slot it loses later puts no picture out of date.
    bool HasHadItsShadow = false;
};

struct ReflectedZone
{
    ZoneId Id{};
    Aabb3d Bounds;
};

// What the pictures of one frame are taken of. The lights are those that stand still.
struct ReflectedSurroundings
{
    std::span<const ReflectedLight> Lights;
    std::span<const ReflectedZone> Zones;
    const RenderLightSet& Settings;
};

// Changes when a picture of the room in `box` taken from `capturePoint` would. The order of the lights and
// the zones does not count. Meshes, materials and textures are not in it.
[[nodiscard]] std::uint64_t HashReflectedContent(const Aabb3d& box, const Vec3d& capturePoint,
                                                 const ReflectedSurroundings& surroundings);
