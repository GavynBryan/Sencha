#pragma once

#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <physics/LocalCollisionSets.h>

#include <optional>

class PhysicsWorld;
class World;

// How a carrier reaches a body: straight, or through one link.
struct CarryReach
{
    float Distance = 0.0f; // metres from the aim to the body's nearest side
    std::optional<LocalCollisionKey> EntryAperture{};
    Quatf BodyToCarrier = Quatf::Identity();
};

// The way the carrier's aim meets the body. Where the aim does not meet it, the shortest: straight, or through an
// active link that a traveller may enter, where the line to the body passes its opening. `body` is in the simulation.
// With `sets`, the aim meets the local collision sets at the apertures it passes.
[[nodiscard]] CarryReach CarryReachOf(const World& world, const PhysicsWorld& physics, const LocalCollisionSets* sets,
                                      EntityId carrier, EntityId body);
