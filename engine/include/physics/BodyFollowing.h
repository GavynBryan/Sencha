#pragma once

#include <ecs/EntityId.h>
#include <physics/PhysicsTypes.h>

class World;
struct RigidBody;

// Whether each machine simulates its own, so that no two agree where it is (docs/physics/rigid-bodies.md, "Debris").
[[nodiscard]] bool IsDebris(const RigidBody& body);

// Whether another machine simulates the body, and here it goes where that one says it is: any dynamic body on a client
// that is no debris (docs/physics/rigid-bodies.md, "Bodies on a client").
[[nodiscard]] bool IsFollowedHere(const World& world, EntityId entity, const RigidBody& body);

// How the body moves on this machine. A followed one is moved to its entity's pose, as a platform is.
[[nodiscard]] BodyMotion MotionHere(const World& world, EntityId entity, const RigidBody& body);
