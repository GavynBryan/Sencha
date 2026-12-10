#pragma once

// Internal Jolt-side header: the one way a triangle-mesh collision shape is
// made, for the cook's baked blob and a mesh built at run time alike.

#include <Jolt/Jolt.h>

#include <Jolt/Geometry/IndexedTriangle.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

// Degenerate and repeated triangles are dropped first.
[[nodiscard]] JPH::MeshShapeSettings SanitizedMeshSettings(JPH::VertexList vertices,
                                                           JPH::IndexedTriangleList triangles);

[[nodiscard]] JPH::Shape::ShapeResult BuildTriangleMeshShape(JPH::VertexList vertices,
                                                             JPH::IndexedTriangleList triangles);
