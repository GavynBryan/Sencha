#include <fluid/FluidSolidGeometry.h>

#include <assets/static_mesh/MeshValidation.h>
#include <physics/FluidSolidShape.h>

#include <initializer_list>

namespace
{
// The way a flat face looks, and its texture runs across it and down it.
struct FaceAxes
{
    Vec3d Normal;
    Vec3d Across;
    Vec3d Down;
};

const FaceAxes kTop{ Vec3d(0.0f, 1.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) };
const FaceAxes kUnderside{ Vec3d(0.0f, -1.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f) };

// Of a wall between two points of the top.
FaceAxes WallAxes(const Vec3d& from, const Vec3d& to)
{
    const Vec3d up = kTop.Normal;
    const Vec3d normal = up.Cross(to - from).Normalized();
    return { normal, up.Cross(normal), -up };
}

// Makes a slab's faces, whose texture counts from `First`.
struct SlabMesh
{
    Vec3d First;
    std::vector<StaticMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices;

    void AddVertex(const Vec3d& point, const FaceAxes& axes)
    {
        const float handedness = axes.Normal.Cross(axes.Across).Dot(axes.Down) < 0.0f ? -1.0f : 1.0f;
        const Vec3d at = First + point;
        Vertices.push_back({ .Position = point,
                             .Normal = axes.Normal,
                             .Uv0 = Vec2d(axes.Across.Dot(at), axes.Down.Dot(at)),
                             .Tangent = Vec4(axes.Across.X, axes.Across.Y, axes.Across.Z, handedness) });
    }
    void AddTriangle(std::uint32_t first, std::initializer_list<std::uint32_t> corners)
    {
        for (const std::uint32_t corner : corners)
            Indices.push_back(first + corner);
    }
};
} // namespace

MeshGeometry FluidSolidGeometry(const FluidSolidTile& tile, const FluidSolid& solid, Vec2d corner)
{
    const FluidSolidSlab slab = FluidSolidSlabOf(tile, solid);
    const Vec3d down(0.0f, -slab.Thickness, 0.0f);
    MeshGeometry mesh;
    if (slab.TopFaces.empty())
        return mesh;
    const auto topPoints = static_cast<std::uint32_t>(slab.Top.size());
    SlabMesh faces{ .First = Vec3d(corner.X, 0.0f, corner.Y), .Vertices = {}, .Indices = {} };
    faces.Vertices.reserve(slab.Top.size() * 2 + slab.Walls.size() * 4);
    faces.Indices.reserve(slab.TopFaces.size() * 2 + slab.Walls.size() * 6);

    for (const Vec3d& point : slab.Top)
        faces.AddVertex(point, kTop);
    for (const Vec3d& point : slab.Top)
        faces.AddVertex(point + down, kUnderside);
    for (std::size_t face = 0; face < slab.TopFaces.size(); face += 3)
    {
        const std::uint32_t a = slab.TopFaces[face];
        const std::uint32_t b = slab.TopFaces[face + 1];
        const std::uint32_t c = slab.TopFaces[face + 2];
        faces.AddTriangle(0, { a, b, c });
        faces.AddTriangle(topPoints, { a, c, b });
    }
    for (const auto& [from, to] : slab.Walls)
    {
        const Vec3d start = slab.Top[from];
        const Vec3d end = slab.Top[to];
        const FaceAxes axes = WallAxes(start, end);
        const auto first = static_cast<std::uint32_t>(faces.Vertices.size());
        for (const Vec3d& point : { end + down, start + down, start, end })
            faces.AddVertex(point, axes);
        faces.AddTriangle(first, { 0, 1, 2 });
        faces.AddTriangle(first, { 0, 2, 3 });
    }
    AppendMeshSection(mesh, faces.Vertices, faces.Indices, 0);
    RecomputeMeshBounds(mesh);
    return mesh;
}
