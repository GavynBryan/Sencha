#pragma once

// Internal Jolt-side header: the surface of one part of a shape, where it is not simply its body's
// (docs/physics/rigid-bodies.md, "Surfaces").

#include <physics/PhysicsTypes.h>

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <vector>

// The different surfaces of one mesh, as its triangles name them.
class SurfaceMaterials
{
public:
    [[nodiscard]] JPH::uint32 IndexOf(const BodySurface& surface);
    [[nodiscard]] JPH::PhysicsMaterialList List() const;

private:
    std::vector<BodySurface> Surfaces;
};

[[nodiscard]] BodySurface SurfaceAt(const JPH::Body& body, const JPH::SubShapeID& part);

// Contacts go by the surfaces that touch, combined as the backend combines two bodies'.
void CombineBySurface(JPH::PhysicsSystem& system);
