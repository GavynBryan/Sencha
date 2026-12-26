#pragma once

#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/LocalCollisionSets.h>

#include <optional>

class LinkPath;
class PhysicsWorld;
class World;
struct ApertureFrame;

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

// Whether an eye meets a body by the opening `entered` alone, whose plane `opening` is. An eye that is past openings
// already (HeldPoint::Past) meets it when that is the one. Otherwise the line to the body's middle, taken back through
// the link, has to pass the opening. `eye` and `middle` are in the carrier's space, `radius` is the body's.
[[nodiscard]] bool EyeMeetsBodyBy(const LocalCollisionKey& entered, const ApertureFrame& opening, const Vec3d& eye,
                                  const LinkPath& eyeIsPast, const Vec3d& middle, float radius);
