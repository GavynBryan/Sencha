// A fluid's surface is cut into squares on lines fixed in the world, so the corners waves move
// are no further apart than asked, and surfaces laid side by side never part where they meet.

#include "document/FluidSurfaceGrid.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace
{
const Vec3d kUp = Vec3d::Up();

// A level rectangle `width` along x and `depth` along z from `corner`.
CookFace Rectangle(const Vec3d& corner, float width, float depth)
{
    const auto at = [&](float x, float z) {
        return StaticMeshVertex{ .Position = corner + Vec3d(x, 0.0f, z), .Uv0 = Vec2d(x, z) };
    };
    CookFace face;
    face.Triangles = { at(0, 0), at(0, depth), at(width, depth), at(0, 0), at(width, depth), at(width, 0) };
    return face;
}

Transform3f TurnedAndMoved()
{
    Transform3f transform = Transform3f::Identity();
    transform.Position = Vec3d(1.3f, 4.0f, -0.7f);
    transform.Rotation = Quatf::FromAxisAngle(kUp, std::numbers::pi_v<float> / 5);
    transform.Scale = Vec3d(2.0f, 1.0f, 1.5f);
    return transform;
}

float AreaOf(const std::vector<StaticMeshVertex>& triangles)
{
    float area = 0.0f;
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
        area += (triangles[first + 1].Position - triangles[first].Position)
                    .Cross(triangles[first + 2].Position - triangles[first].Position)
                    .Dot(kUp)
            * 0.5f;
    return area;
}

// The places along z of every corner on the line x = `x`, in order and each once.
std::vector<float> CornersAlong(const std::vector<CookFace>& faces, float x)
{
    std::vector<float> places;
    for (const CookFace& face : faces)
        for (const StaticMeshVertex& vertex : face.Triangles)
            if (std::abs(vertex.Position.X - x) < 1e-4f)
                places.push_back(vertex.Position.Z);
    std::ranges::sort(places);
    const auto same = std::ranges::unique(places, [](float a, float b) { return b - a < 1e-4f; });
    places.erase(same.begin(), same.end());
    return places;
}
} // namespace

TEST(FluidSurfaceGrid, NoTriangleIsWiderThanItsCellAndNoneOfTheSurfaceIsLost)
{
    constexpr float cell = 0.5f;
    const CookFace whole = Rectangle(Vec3d(-1.0f, 0.0f, -2.0f), 3.0f, 2.5f);
    const Transform3f toWorld = TurnedAndMoved();
    const std::vector<CookFace> cut = CutIntoCells({ whole }, toWorld, kUp, cell);
    ASSERT_EQ(cut.size(), 1u);

    const std::vector<StaticMeshVertex>& triangles = cut[0].Triangles;
    EXPECT_NEAR(AreaOf(triangles), AreaOf(whole.Triangles), 1e-3f) << "lost some, or turned some over";
    for (std::size_t index = 0; index < triangles.size(); ++index)
    {
        const std::size_t next = index % 3 == 2 ? index - 2 : index + 1;
        const Vec3d edge = toWorld.TransformVector(triangles[next].Position - triangles[index].Position);
        EXPECT_LT(edge.Magnitude(), cell * std::numbers::sqrt2_v<float> + 1e-3f);
        // The whole rectangle's uv is its place from its corner.
        EXPECT_NEAR(triangles[index].Uv0.X, triangles[index].Position.X + 1.0f, 1e-4f);
        EXPECT_NEAR(triangles[index].Uv0.Y, triangles[index].Position.Z + 2.0f, 1e-4f);
    }
}

TEST(FluidSurfaceGrid, SurfacesSideBySideMeetCornerToCorner)
{
    constexpr float cell = 0.4f;
    const std::vector<CookFace> left =
        CutIntoCells({ Rectangle(Vec3d(-3.1f, 0.0f, 0.0f), 3.1f, 5.0f) }, Transform3f::Identity(), kUp, cell);
    const std::vector<CookFace> right =
        CutIntoCells({ Rectangle(Vec3d(0.0f, 0.0f, 0.0f), 1.7f, 5.0f) }, Transform3f::Identity(), kUp, cell);
    const std::vector<float> seam = CornersAlong(left, 0.0f);
    const std::vector<float> other = CornersAlong(right, 0.0f);
    ASSERT_GE(seam.size(), 13u);
    ASSERT_EQ(seam.size(), other.size());
    for (std::size_t index = 0; index < seam.size(); ++index)
        EXPECT_NEAR(seam[index], other[index], 1e-4f);
}

TEST(FluidSurfaceGrid, NeighbouringCellsShareTheirCornersExactly)
{
    const std::vector<CookFace> cut =
        CutIntoCells({ Rectangle(Vec3d(-2.3f, 0.0f, -3.1f), 5.3f, 4.7f) }, TurnedAndMoved(), kUp, 0.7f);
    const std::vector<StaticMeshVertex>& triangles = cut[0].Triangles;
    ASSERT_GT(triangles.size(), 300u);
    for (const StaticMeshVertex& a : triangles)
        for (const StaticMeshVertex& b : triangles)
        {
            const bool near = Vec3d::Distance(a.Position, b.Position) < 1e-4f;
            ASSERT_TRUE(!near || a.Position == b.Position) << a.Position << " beside " << b.Position;
        }
}

TEST(FluidSurfaceGrid, ALakeIsCutCoarserThanAskedRatherThanIntoTooManyCells)
{
    const std::vector<CookFace> pool = { Rectangle(Vec3d::Zero(), 10.0f, 10.0f) };
    EXPECT_EQ(CellFor(pool, Transform3f::Identity(), 0.25f), 0.25f);
    EXPECT_EQ(CellFor(pool, Transform3f::Identity(), 0.0f), kMinFluidSurfaceCell);
    EXPECT_EQ(CellFor(pool, Transform3f::Identity(), 0.001f), kMinFluidSurfaceCell);

    const std::vector<CookFace> lake = { Rectangle(Vec3d::Zero(), 512.0f, 512.0f) };
    const float cell = CellFor(lake, Transform3f::Identity(), 0.25f);
    EXPECT_NEAR(512.0f * 512.0f / (cell * cell), static_cast<float>(kMaxFluidSurfaceCells), 1.0f);
}

TEST(FluidSurfaceGrid, OnlyAMoveAcrossTheLinesTakesASurfaceOffThem)
{
    EXPECT_TRUE(MovesByWholeCells(Vec3d(0.5f, 0.33f, -1.25f), kUp, 0.25f));
    EXPECT_FALSE(MovesByWholeCells(Vec3d(0.5f, 0.0f, 0.1f), kUp, 0.25f));
}
