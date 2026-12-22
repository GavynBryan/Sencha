#pragma once

// Internal Jolt-side header: the surface of one part of a shape, where it is not simply its body's
// (docs/physics/rigid-bodies.md, "Surfaces").

#include <physics/PhysicsTypes.h>

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <span>
#include <vector>

struct PhysicsWorldImpl;

// The different surfaces of one mesh, as its triangles name them.
class MeshSurfaceTable
{
public:
    [[nodiscard]] JPH::uint32 IndexOf(const BodySurface& surface);
    [[nodiscard]] JPH::PhysicsMaterialList List() const;

private:
    std::vector<BodySurface> Surfaces;
};

// Gives a cooked mesh the kinds its triangles name by index. They grip as their body does. An index
// past the last kind has none. False when it is no mesh, or there are more than a mesh can name.
[[nodiscard]] bool NameSurfaces(JPH::Shape& mesh, std::span<const GameplayTagId> kinds);

// `ofBody` where `material` does not say otherwise.
[[nodiscard]] BodySurface SurfaceOf(const JPH::PhysicsMaterial* material, const BodySurface& ofBody);
// Its Kind leaves out BodyDesc::SurfaceKind, which only the world knows: ask SurfaceKindAt for that.
[[nodiscard]] BodySurface SurfaceAt(const JPH::Body& body, const JPH::SubShapeID& part);
// What `part` is made of, or its body where the part does not say.
[[nodiscard]] GameplayTagId SurfaceKindAt(const PhysicsWorldImpl& world, const JPH::Body& body,
                                          const JPH::SubShapeID& part);

// Contacts go by the surfaces that touch, combined as the backend combines two bodies'.
void CombineBySurface(JPH::PhysicsSystem& system);
