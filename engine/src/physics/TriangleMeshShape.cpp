#include "TriangleMeshShape.h"

JPH::MeshShapeSettings SanitizedMeshSettings(JPH::VertexList vertices, JPH::IndexedTriangleList triangles)
{
    JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    settings.Sanitize();
    return settings;
}

JPH::Shape::ShapeResult BuildTriangleMeshShape(JPH::VertexList vertices, JPH::IndexedTriangleList triangles)
{
    return SanitizedMeshSettings(std::move(vertices), std::move(triangles)).Create();
}
