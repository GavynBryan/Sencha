#include "AcousticCookInput.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace
{
// Metres of air kept over a zone's highest solid, for open ground.
constexpr float kAirOverSolids = 8.0f;

std::array<float, 9> CoordinatesOf(const Triangle3d& triangle)
{
    const Vec3d& a = triangle.V0;
    const Vec3d& b = triangle.V1;
    const Vec3d& c = triangle.V2;
    return { a.X, a.Y, a.Z, b.X, b.Y, b.Z, c.X, c.Y, c.Z };
}
} // namespace

std::optional<AcousticCookInput> CollectAcousticCookInput(const StaticCollisionGeometry& solid,
                                                          std::span<const ProbeHaloZone> neighbours)
{
    if (solid.Indices.empty())
        return std::nullopt;
    AcousticCookInput input{ .Params = {}, .Zone = solid.Bounds, .NeighbourSolids = {} };
    input.Zone.Max.Y += kAirOverSolids;
    for (const ProbeHaloZone& neighbour : neighbours)
        std::ranges::copy_if(neighbour.Solids, std::back_inserter(input.NeighbourSolids),
                             [&](const Triangle3d& triangle) { return BoundsOf(triangle).Intersects(input.Zone); });
    std::ranges::sort(input.NeighbourSolids, {}, CoordinatesOf);
    return input;
}

AcousticBakeResult BakeAcoustics(const StaticCollisionGeometry& solid, const AcousticCookInput& input)
{
    std::vector<Triangle3d> triangles;
    triangles.reserve(solid.Indices.size() / 3 + input.NeighbourSolids.size());
    for (std::size_t i = 0; i + 2 < solid.Indices.size(); i += 3)
        triangles.push_back({ solid.Positions[solid.Indices[i]], solid.Positions[solid.Indices[i + 1]],
                              solid.Positions[solid.Indices[i + 2]] });
    const auto own = static_cast<std::uint32_t>(triangles.size());
    triangles.insert(triangles.end(), input.NeighbourSolids.begin(), input.NeighbourSolids.end());
    TriangleBvh geometry;
    geometry.Build(std::move(triangles));
    return BakeAcousticZone({ .Geometry = geometry,
                              .OwnTriangleCount = own,
                              .Materials = solid.TriangleSurfaces,
                              .Zone = input.Zone },
                            input.Params);
}
