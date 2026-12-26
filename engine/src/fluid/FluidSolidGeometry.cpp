#include <fluid/FluidSolidGeometry.h>

#include <assets/static_mesh/MeshValidation.h>
#include <physics/FluidSolidShape.h>

#include <cmath>
#include <numeric>

namespace
{
// Square metres, twice over, under which a face is not drawn.
constexpr float kLeastSquare = 1.0e-6f;

// The way a face's texture runs across it, and down it.
struct FaceAxes
{
    Vec3d Across;
    Vec3d Down;
};

FaceAxes AxesOf(const Vec3d& normal)
{
    if (std::abs(normal.Y) > 0.5f)
        return { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) };
    return { Vec3d(0.0f, 1.0f, 0.0f).Cross(normal), Vec3d(0.0f, -1.0f, 0.0f) };
}
} // namespace

MeshGeometry FluidSolidGeometry(const FluidSolidTile& tile, const FluidSolid& solid, Vec2d corner)
{
    const std::vector<Vec3d> triangles = FluidSolidTriangles(tile, solid);
    MeshGeometry mesh;
    const Vec3d first(corner.X, 0.0f, corner.Y);
    std::vector<StaticMeshVertex> vertices;
    vertices.reserve(triangles.size());
    for (std::size_t face = 0; face < triangles.size(); face += 3)
    {
        const Vec3d square = (triangles[face + 1] - triangles[face]).Cross(triangles[face + 2] - triangles[face]);
        // A corner that is only just solid has its edge on itself, and faces with no area about it.
        if (square.SqrMagnitude() < kLeastSquare * kLeastSquare)
            continue;
        const Vec3d normal = square.Normalized();
        const FaceAxes axes = AxesOf(normal);
        const float handedness = normal.Cross(axes.Across).Dot(axes.Down) < 0.0f ? -1.0f : 1.0f;
        for (std::size_t point = face; point < face + 3; ++point)
        {
            const Vec3d at = first + triangles[point];
            vertices.push_back({ .Position = triangles[point],
                                 .Normal = normal,
                                 .Uv0 = Vec2d(axes.Across.Dot(at), axes.Down.Dot(at)),
                                 .Tangent = Vec4(axes.Across.X, axes.Across.Y, axes.Across.Z, handedness) });
        }
    }
    if (vertices.empty())
        return mesh;
    std::vector<std::uint32_t> indices(vertices.size());
    std::iota(indices.begin(), indices.end(), 0u);
    AppendMeshSection(mesh, vertices, indices, 0);
    RecomputeMeshBounds(mesh);
    return mesh;
}
