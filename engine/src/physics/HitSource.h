#pragma once

// Internal Jolt-side header. What a hit on a body strikes: the body's entity, or
// for a body given BodyDesc::TriangleSources, the source of the triangle hit.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>

#include <physics/PhysicsWorld.h>

#include <span>

struct PhysicsWorldImpl;

// The source of the triangle `part` names, on a body given triangle sources; none
// on any other body. `shape` is the body's own.
[[nodiscard]] const TriangleSource* TriangleSourceOf(const PhysicsWorldImpl& world, JPH::BodyID body,
                                                     const JPH::Shape& shape, const JPH::SubShapeID& part);

// The struck triangle's source on a body given them, else the body's entity. Surface.Kind is filled in for both.
[[nodiscard]] TriangleSource SourceOfHit(const PhysicsWorldImpl& world, const JPH::Body& body,
                                         const JPH::SubShapeID& part);
// The same, locking the body to read it; no source for one that is invalid or gone.
[[nodiscard]] TriangleSource SourceOfHit(const PhysicsWorldImpl& world, JPH::BodyID body, const JPH::SubShapeID& part);

// A body without an entity is never ignored, though a caller with none to ignore may say so.
[[nodiscard]] bool IsIgnored(std::span<const EntityId> ignored, EntityId entity);

// Whether a filter that ignores `ignored` passes over what `part` of `body` names. A
// body with triangle sources is never ignored whole, so its triangles are asked here.
[[nodiscard]] bool IgnoresTriangle(const PhysicsWorldImpl& world, std::span<const EntityId> ignored, JPH::BodyID body,
                                   const JPH::Shape& shape, const JPH::SubShapeID& part);
