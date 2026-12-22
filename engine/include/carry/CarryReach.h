#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsTypes.h>

#include <optional>

class PhysicsWorld;
class World;

// How far a body's nearest side is from where it would be held from, and which way.
struct CarryReach
{
    float Distance = 0.0f; // metres
    // The aperture the way goes in by; none for the straight way.
    std::optional<LocalCollisionKey> Through{};
    // What takes the body's space back into the one the way starts in.
    Transform3f Back = Transform3f::Identity();
};

// The shorter of the straight way and the ways through one active link that a traveller may enter. Through a link,
// the line from `origin` to the body's nearest side has to pass the aperture from its front.
[[nodiscard]] CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const Vec3d& origin,
                                      PhysicsBodyId body);
