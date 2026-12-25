// Points over a mesh's surface: as many to each part as it has area, whatever its triangles, and on it.

#include "geometry/EvenSurfacePoints.h"

#include <assets/static_mesh/MeshGeometry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace
{
// A square a metre wide on the ground from `x`, `across` squares of two triangles to a side.
void AppendSquare(MeshGeometry& mesh, float x, int across)
{
    const float width = 1.0f / static_cast<float>(across);
    for (int row = 0; row < across; ++row)
        for (int column = 0; column < across; ++column)
        {
            const auto first = static_cast<std::uint32_t>(mesh.Vertices.size());
            for (const Vec2d& corner : { Vec2d(0, 0), Vec2d(1, 0), Vec2d(1, 1), Vec2d(0, 1) })
            {
                StaticMeshVertex vertex{};
                vertex.Position = { x + (static_cast<float>(column) + corner.X) * width, 0.0f,
                                    (static_cast<float>(row) + corner.Y) * width };
                mesh.Vertices.push_back(vertex);
            }
            for (const std::uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u })
                mesh.Indices.push_back(first + index);
        }
}
} // namespace

TEST(EvenSurfacePoints, EveryPartHasAsManyAsItsAreaHoweverFinelyItIsModelled)
{
    MeshGeometry mesh;
    AppendSquare(mesh, 0.0f, 1);
    AppendSquare(mesh, 5.0f, 40);
    const std::vector<SurfacePoint> points = EvenSurfacePoints(mesh, 1000);
    EXPECT_NEAR(static_cast<double>(points.size()), 1000.0, 1.0);
    const auto coarse = std::ranges::count_if(points, [](const SurfacePoint& point) { return point.Position.X < 2.0f; });
    EXPECT_NEAR(static_cast<double>(coarse), 500.0, 2.0);

    // Every quarter of the one large square has its share.
    for (const Vec2d& corner : { Vec2d(0, 0), Vec2d(0.5f, 0), Vec2d(0, 0.5f), Vec2d(0.5f, 0.5f) })
        EXPECT_NEAR(static_cast<double>(std::ranges::count_if(points, [&](const SurfacePoint& point) {
                        return point.Position.X >= corner.X && point.Position.X < corner.X + 0.5f
                            && point.Position.Z >= corner.Y && point.Position.Z < corner.Y + 0.5f;
                    })), 125.0, 8.0);
}

TEST(EvenSurfacePoints, EachKnowsTheCornerItIsNearest)
{
    MeshGeometry mesh;
    AppendSquare(mesh, 0.0f, 3);
    for (const SurfacePoint& point : EvenSurfacePoints(mesh, 200))
        EXPECT_LT((mesh.Vertices[point.Vertex].Position - point.Position).Magnitude(), 0.3f);
}

TEST(EvenSurfacePoints, AMeshWithoutAreaHasNone)
{
    MeshGeometry mesh;
    EXPECT_TRUE(EvenSurfacePoints(mesh, 100).empty());
    mesh.Vertices.resize(3);
    mesh.Indices = { 0, 1, 2 };
    EXPECT_TRUE(EvenSurfacePoints(mesh, 100).empty());
}
