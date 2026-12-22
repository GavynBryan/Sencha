#include <assets/cook/StaticCollisionGeometry.h>

#include <physics/PhysicsTypes.h>

#include <algorithm>
#include <iterator>

namespace
{
std::uint8_t SurfaceIndexOf(StaticCollisionGeometry& geometry, const CookFace& face, const SurfaceByMaterialPath& surfaces)
{
    const auto named = surfaces.find(face.Material.Path);
    if (named == surfaces.end() || named->second.empty())
        return 0;
    const auto found = std::ranges::find(geometry.Surfaces, named->second);
    if (found == geometry.Surfaces.end() && geometry.Surfaces.size() == kMaxSurfacesOfMesh)
    {
        if (std::ranges::find(geometry.SurfacesLeftOut, named->second) == geometry.SurfacesLeftOut.end())
            geometry.SurfacesLeftOut.push_back(named->second);
        return 0;
    }
    const auto index = static_cast<std::uint8_t>(std::distance(geometry.Surfaces.begin(), found));
    if (found == geometry.Surfaces.end())
        geometry.Surfaces.push_back(named->second);
    return index;
}
} // namespace

StaticCollisionGeometry CollectStaticCollisionGeometry(std::span<const CookBrushGeometry> brushes,
                                                       const SurfaceByMaterialPath& surfaces)
{
    StaticCollisionGeometry geometry;
    for (const CookBrushGeometry& brush : brushes)
        for (const CookFace& face : brush.Faces)
        {
            for (const StaticMeshVertex& vertex : face.Triangles)
            {
                geometry.Indices.push_back(static_cast<std::uint32_t>(geometry.Positions.size()));
                geometry.Positions.push_back(vertex.Position);
                geometry.Bounds.ExpandToInclude(vertex.Position);
            }
            geometry.TriangleSurfaces.insert(geometry.TriangleSurfaces.end(), face.Triangles.size() / 3,
                                             SurfaceIndexOf(geometry, face, surfaces));
        }
    return geometry;
}
