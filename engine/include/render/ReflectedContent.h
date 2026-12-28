#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <render/LightSelection.h>

#include <cstdint>
#include <span>

// How far a picture of a room sees, in metres.
inline constexpr float kReflectionReach = 200.0f;

struct ReflectedLight
{
    ForwardLightCandidate Light;
    // Stays set once the light has had one up to date: a slot it loses later puts no picture out of date.
    bool HasHadItsShadow = false;
    // Not in the hash: a picture drawn with it is taken again once the shadow is drawn anew.
    bool ShadowIsOutOfDate = false;
};

// Anything but a light that a picture may show, as finely as its host tells changes apart: a whole zone, or a block of meshes.
struct ReflectedPart
{
    // Another number once it would look otherwise or stand elsewhere.
    std::uint64_t Content = 0;
    Aabb3d Bounds;
};

// What the pictures of one frame are taken of. The lights are those that stand still.
struct ReflectedSurroundings
{
    std::span<const ReflectedLight> Lights;
    std::span<const ReflectedPart> Parts;
    // The main view's. Only its settings and its probe volumes are read.
    const RenderLightSet& Settings;
};

// Changes when a picture of the room in `box` taken from `capturePoint` would, apart from what
// docs/renderer/reflections.md, "Out of date", leaves out. The order of the lights and the parts does not count.
[[nodiscard]] std::uint64_t HashReflectedContent(const Aabb3d& box, const Vec3d& capturePoint,
                                                 const ReflectedSurroundings& surroundings);
