#pragma once

// Internal Jolt-side header: the one way a triangle-mesh collision shape is
// made, for the cook's baked blob and a mesh built at run time alike.

#include <Jolt/Jolt.h>

#include <Jolt/Geometry/Triangle.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>

// Corners within `shareWithin` of each other become one vertex, which is how
// Jolt knows two triangles are one surface and its flat edges are not struck;
// 0 shares only corners at the same position. Degenerate triangles
// are dropped, and repeated ones of the same material and user data.
[[nodiscard]] JPH::MeshShapeSettings TriangleMeshSettings(const JPH::TriangleList& triangles, float shareWithin);
