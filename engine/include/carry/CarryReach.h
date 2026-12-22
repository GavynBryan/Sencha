#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LocalCollisionSets.h>

#include <optional>

class PhysicsWorld;
class World;

// How far a body's nearest side is from its carrier's aim, and which way.
struct CarryReach
{
    float Distance = 0.0f; // metres
    // The aperture the way goes in by; none for the straight way.
    std::optional<LocalCollisionKey> Through{};
    // What takes the body's space back into the carrier's.
    Transform3f Back = Transform3f::Identity();
};

// The way the carrier's aim meets the body: straight, or through one active link that a traveller may enter. Where the
// aim does not meet it, the shortest of those, a line through a link passing the aperture from its front. `body` is in
// the simulation. With `sets`, the aim meets the local collision sets at the apertures it passes.
[[nodiscard]] CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const LocalCollisionSets* sets,
                                      EntityId carrier, EntityId body);
