#include <assets/cook/StaticCollisionGeometry.h>

#include <physics/PhysicsTypes.h>

#include <algorithm>
#include <iterator>
#include <ranges>

namespace
{
std::uint8_t SurfaceIndexOf(StaticCollisionGeometry& geometry, std::string_view surface)
{
    const auto found = std::ranges::find(geometry.Surfaces, surface);
    if (found == geometry.Surfaces.end() && geometry.Surfaces.size() == kMaxSurfacesOfMesh)
    {
        if (std::ranges::find(geometry.SurfacesLeftOut, surface) == geometry.SurfacesLeftOut.end())
            geometry.SurfacesLeftOut.emplace_back(surface);
        return 0;
    }
    const auto index = static_cast<std::uint8_t>(std::distance(geometry.Surfaces.begin(), found));
    if (found == geometry.Surfaces.end())
        geometry.Surfaces.emplace_back(surface);
    return index;
}

template <typename Corners>
void AppendCorners(StaticCollisionGeometry& geometry, const Corners& corners, std::string_view surface)
{
    for (const Vec3d& corner : corners)
    {
        geometry.Indices.push_back(static_cast<std::uint32_t>(geometry.Positions.size()));
        geometry.Positions.push_back(corner);
        geometry.Bounds.ExpandToInclude(corner);
    }
    geometry.TriangleSurfaces.insert(geometry.TriangleSurfaces.end(), std::ranges::size(corners) / 3,
                                     SurfaceIndexOf(geometry, surface));
}

std::string_view SurfaceOf(const CookFace& face, const SurfaceByMaterialPath& surfaces)
{
    const auto named = surfaces.find(face.Material.Path);
    return named != surfaces.end() ? std::string_view(named->second) : std::string_view{};
}
} // namespace

StaticCollisionGeometry CollectStaticCollisionGeometry(std::span<const CookBrushGeometry> brushes,
                                                       const SurfaceByMaterialPath& surfaces)
{
    StaticCollisionGeometry geometry;
    for (const CookBrushGeometry& brush : brushes)
        for (const CookFace& face : brush.Faces)
            AppendCorners(geometry, face.Triangles | std::views::transform(&StaticMeshVertex::Position),
                          SurfaceOf(face, surfaces));
    return geometry;
}

void AppendSolid(StaticCollisionGeometry& geometry, std::span<const Vec3d> corners, std::string_view surface)
{
    AppendCorners(geometry, corners, surface);
}
