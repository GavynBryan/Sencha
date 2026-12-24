#pragma once

// Internal Jolt-side header: what bodies that move into a character do to it, and it to them, by the mass of each
// (docs/physics/rigid-bodies.md, "Blows on a character").

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

struct PhysicsWorldImpl;

// Everything a body reaches in `seconds` strikes the character that is about to move at `velocity`: slows, and is
// moved out of it. Returns the velocity the character is left with.
[[nodiscard]] JPH::Vec3 TakeBlows(PhysicsWorldImpl& world, const JPH::CharacterVirtual& character,
                                  JPH::Vec3Arg velocity, float seconds, const JPH::ObjectLayerFilter& layers,
                                  const JPH::BodyFilter& bodies);
