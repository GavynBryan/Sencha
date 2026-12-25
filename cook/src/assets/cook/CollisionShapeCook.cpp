#include <assets/cook/CollisionShapeCook.h>

#include <physics/CollisionShapeBuild.h>

#include <algorithm>
#include <array>
#include <set>

namespace
{
// A triangle by its corners, whichever of them comes first.
using TriangleCorners = std::array<std::array<float, 3>, 3>;

TriangleCorners CornersOf(std::span<const Vec3d> positions, std::span<const std::uint32_t> triangle)
{
    TriangleCorners corners;
    for (std::size_t i = 0; i < corners.size(); ++i)
    {
        const Vec3d& p = positions[triangle[i]];
        corners[i] = { p.X, p.Y, p.Z };
    }
    std::ranges::rotate(corners, std::ranges::min_element(corners));
    return corners;
}
} // namespace

std::vector<std::byte> BakeCollisionBlob(
    std::span<const Vec3d> positions,
    std::span<const uint32_t> indices,
    std::span<const std::uint8_t> triangleSurfaces,
    std::string* error)
{
    if (indices.size() < 3)
    {
        if (error != nullptr)
            *error = "collision cook: fewer than one triangle";
        return {};
    }

    std::vector<std::uint32_t> keptIndices;
    std::vector<std::uint8_t> keptSurfaces;
    keptIndices.reserve(indices.size());
    keptSurfaces.reserve(indices.size() / 3);
    std::set<TriangleCorners> laid;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        const std::span<const std::uint32_t> triangle = indices.subspan(i, 3);
        // Two brushes in one place: a face kept twice would make its edges ones a body catches on.
        if (!laid.insert(CornersOf(positions, triangle)).second)
            continue;
        keptIndices.insert(keptIndices.end(), triangle.begin(), triangle.end());
        keptSurfaces.push_back(i / 3 < triangleSurfaces.size() ? triangleSurfaces[i / 3] : std::uint8_t{ 0 });
    }

    std::vector<std::byte> blob = BuildTriangleMeshBlob(positions, keptIndices, keptSurfaces, error);
    if (blob.empty() && error != nullptr)
        error->insert(0, "collision cook: ");
    return blob;
}
