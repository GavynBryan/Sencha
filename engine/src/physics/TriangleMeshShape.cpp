#include "TriangleMeshShape.h"

#include <Jolt/Physics/Collision/Shape/MeshShape.h>

JPH::Shape::ShapeResult BuildTriangleMeshShape(JPH::VertexList vertices, JPH::IndexedTriangleList triangles)
{
    JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    settings.Sanitize();
    return settings.Create();
}
