#include <assets/cook/StaticCollisionGeometry.h>

StaticCollisionGeometry CollectStaticCollisionGeometry(std::span<const CookBrushGeometry> brushes)
{
    StaticCollisionGeometry geometry;
    for (const CookBrushGeometry& brush : brushes)
        for (const CookFace& face : brush.Faces)
            for (const StaticMeshVertex& vertex : face.Triangles)
            {
                geometry.Indices.push_back(static_cast<std::uint32_t>(geometry.Positions.size()));
                geometry.Positions.push_back(vertex.Position);
                geometry.Bounds.ExpandToInclude(vertex.Position);
            }
    return geometry;
}
