#include "TriangleMeshShape.h"

#include <Jolt/Geometry/Indexify.h>

JPH::MeshShapeSettings TriangleMeshSettings(const JPH::TriangleList& triangles, float shareWithin)
{
    JPH::VertexList vertices;
    JPH::IndexedTriangleList indexed;
    JPH::Indexify(triangles, vertices, indexed, shareWithin);
    return JPH::MeshShapeSettings(std::move(vertices), std::move(indexed)); // sanitizes
}
