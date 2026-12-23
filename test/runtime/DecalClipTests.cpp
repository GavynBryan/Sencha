// A decal is the surface's own triangles cut to its box: it lies exactly on them, is lit as they are,
// and shows its picture the right way round however the surface is placed.

#include <render/DecalClip.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

#ifdef SENCHA_ENABLE_COOK
#include <assets/cook/MeshCook.h>
#endif

namespace
{
constexpr float kRightAngle = std::numbers::pi_v<float> / 2.0f;

struct Mesh
{
    std::vector<StaticMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices;

    // A flat face as two triangles, its corners given counter-clockwise from in front.
    void AddQuad(const std::array<Vec3d, 4>& corners)
    {
        const Vec3d normal = (corners[1] - corners[0]).Cross(corners[3] - corners[0]).Normalized();
        const auto first = static_cast<std::uint32_t>(Vertices.size());
        for (const Vec3d& corner : corners)
            Vertices.push_back({ .Position = corner, .Normal = normal });
        for (const std::uint32_t offset : { 0u, 1u, 2u, 0u, 2u, 3u })
            Indices.push_back(first + offset);
    }

    [[nodiscard]] DecalSurface PlacedAt(const Transform3f& toWorld) const { return { Vertices, Indices, toWorld }; }
    [[nodiscard]] DecalSurface AtOrigin() const { return PlacedAt(Transform3f::Identity()); }
};

// A wall in the plane z = 0 that faces +Z, `reach` metres each way from the origin.
Mesh Wall(float reach = 5.0f)
{
    Mesh wall;
    wall.AddQuad({ Vec3d(-reach, -reach, 0), Vec3d(reach, -reach, 0), Vec3d(reach, reach, 0), Vec3d(-reach, reach, 0) });
    return wall;
}

float AreaOf(const DecalGeometry& decal)
{
    float area = 0.0f;
    for (std::size_t first = 0; first + 2 < decal.Indices.size(); first += 3)
    {
        const Vec3d& a = decal.Vertices[decal.Indices[first]].Position;
        const Vec3d& b = decal.Vertices[decal.Indices[first + 1]].Position;
        const Vec3d& c = decal.Vertices[decal.Indices[first + 2]].Position;
        area += (b - a).Cross(c - a).Magnitude() * 0.5f;
    }
    return area;
}

Vec3d TangentOf(const StaticMeshVertex& vertex)
{
    return Vec3d(vertex.Tangent.X, vertex.Tangent.Y, vertex.Tangent.Z);
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float tolerance = 1.0e-4f)
{
    EXPECT_LT(Vec3d::Distance(actual, expected), tolerance) << actual << " is not " << expected;
}
} // namespace

TEST(DecalClip, AWallTakesThePictureTheRightWayUpAndNoMore)
{
    const DecalBox box{ .Center = Vec3d(1, 2, 0), .Size = Vec3d(2, 1, 0.2f) };
    const DecalGeometry decal = ClipToDecalBox(Wall().AtOrigin(), box);

    EXPECT_NEAR(AreaOf(decal), 2.0f, 1.0e-4f);
    ExpectNear(decal.Bounds.Min, Vec3d(0, 1.5f, 0));
    ExpectNear(decal.Bounds.Max, Vec3d(2, 2.5f, 0));
    for (const StaticMeshVertex& vertex : decal.Vertices)
    {
        EXPECT_EQ(vertex.Position.Z, 0.0f) << "off the wall it lies on";
        EXPECT_NEAR(vertex.Uv0.X, vertex.Position.X / 2.0f, 1.0e-5f);
        EXPECT_NEAR(vertex.Uv0.Y, 2.5f - vertex.Position.Y, 1.0e-5f) << "v runs down the picture";
        ExpectNear(vertex.Normal, Vec3d(0, 0, 1));
        ExpectNear(TangentOf(vertex), Vec3d(1, 0, 0));
    }
}

TEST(DecalClip, APictureIsChosenFromAGrid)
{
    DecalBox box{ .Size = Vec3d(1, 1, 1) };
    box.Picture = Rect2d(0.25f, 0.5f, 0.25f, 0.25f);
    const DecalGeometry decal = ClipToDecalBox(Wall().AtOrigin(), box);
    ASSERT_FALSE(decal.Vertices.empty());
    const auto [left, right] = std::ranges::minmax(decal.Vertices, {}, [](const auto& vertex) { return vertex.Uv0.X; });
    const auto [top, bottom] = std::ranges::minmax(decal.Vertices, {}, [](const auto& vertex) { return vertex.Uv0.Y; });
    EXPECT_EQ(left.Uv0.X, 0.25f);
    EXPECT_EQ(right.Uv0.X, 0.5f);
    EXPECT_EQ(top.Uv0.Y, 0.5f);
    EXPECT_EQ(bottom.Uv0.Y, 0.75f);
}

TEST(DecalClip, ACornerIsWrappedByABoxTurnedBetweenItsWalls)
{
    // Two walls meet along the Y axis, one facing +Z and the other +X.
    Mesh corner;
    corner.AddQuad({ Vec3d(0, -3, 0), Vec3d(3, -3, 0), Vec3d(3, 3, 0), Vec3d(0, 3, 0) });
    corner.AddQuad({ Vec3d(0, -3, 3), Vec3d(0, -3, 0), Vec3d(0, 3, 0), Vec3d(0, 3, 3) });
    const DecalBox box{ .Rotation = Quatf::FromAxisAngle(Vec3d::Up(), kRightAngle / 2.0f), .Size = Vec3d(1, 1, 2) };
    const DecalGeometry decal = ClipToDecalBox(corner.AtOrigin(), box);

    // Each wall is met at 45 degrees, so half the picture's width covers sqrt(2) times as much of it.
    EXPECT_NEAR(AreaOf(decal), std::numbers::sqrt2_v<float>, 1.0e-3f);
    for (const StaticMeshVertex& vertex : decal.Vertices)
        EXPECT_NEAR(TangentOf(vertex).Dot(vertex.Normal), 0.0f, 1.0e-5f);

    DecalBox flatOnOneWall = box;
    flatOnOneWall.Rotation = Quatf::Identity();
    for (const StaticMeshVertex& vertex : ClipToDecalBox(corner.AtOrigin(), flatOnOneWall).Vertices)
        ExpectNear(vertex.Normal, Vec3d(0, 0, 1));
}

TEST(DecalClip, ACutLeavesNoSliver)
{
    const Mesh wall = Wall(1.0f);
    DecalBox box{ .Size = Vec3d(1, 1, 1) };
    // The box reaches over the wall's edge at x = 1 by less than a tenth of a millimetre, then by more.
    box.Center = Vec3d(1.49995f, 0, 0);
    EXPECT_TRUE(ClipToDecalBox(wall.AtOrigin(), box).Vertices.empty());
    box.Center = Vec3d(1.499f, 0, 0);
    EXPECT_NEAR(AreaOf(ClipToDecalBox(wall.AtOrigin(), box)), 0.001f, 1.0e-5f);

    // The wall's own edge stands past the box's by as little: it is kept, not trimmed.
    box.Center = Vec3d(0.49995f, 0, 0);
    const DecalGeometry upToTheEdge = ClipToDecalBox(wall.AtOrigin(), box);
    EXPECT_EQ(upToTheEdge.Bounds.Max.X, 1.0f);
    for (const StaticMeshVertex& vertex : upToTheEdge.Vertices)
        EXPECT_LE(vertex.Uv0.X, 1.0f) << "into the next picture";
}

TEST(DecalClip, ATriangleWithNoAreaTakesNothing)
{
    Mesh line;
    line.Vertices = { { .Position = Vec3d(-1, 0, 0) }, { .Position = Vec3d(0, 0, 0) }, { .Position = Vec3d(1, 0, 0) } };
    line.Indices = { 0, 1, 2 };
    EXPECT_TRUE(ClipToDecalBox(line.AtOrigin(), DecalBox{}).Vertices.empty());
}

TEST(DecalClip, ASurfaceTurnedPastTheAngleIsLeftOut)
{
    const Mesh wall = Wall();
    const auto takes = [&](float turn, float largest) {
        DecalBox box{ .LargestFacingAngle = largest };
        box.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), turn);
        return !ClipToDecalBox(wall.AtOrigin(), box).Vertices.empty();
    };
    EXPECT_TRUE(takes(ToRadians(44.0f), ToRadians(45.0f)));
    EXPECT_FALSE(takes(ToRadians(46.0f), ToRadians(45.0f)));
    EXPECT_FALSE(takes(kRightAngle, kRightAngle)) << "edge-on, whatever the angle allows";
    EXPECT_FALSE(takes(2.0f * kRightAngle, 2.0f * kRightAngle)) << "the far side of a wall";
}

TEST(DecalClip, TheAngleIsMeasuredOnTheSurfaceAsItIsPlaced)
{
    // Leans 45 degrees back as authored, and 76 once stretched four times along its depth.
    Mesh slope;
    slope.AddQuad({ Vec3d(-1, -1, 1), Vec3d(1, -1, 1), Vec3d(1, 1, -1), Vec3d(-1, 1, -1) });
    const DecalBox box{ .Size = Vec3d(1, 1, 20) };
    EXPECT_FALSE(ClipToDecalBox(slope.AtOrigin(), box).Indices.empty());

    const Transform3f stretched(Vec3d::Zero(), Quatf::Identity(), Vec3d(1, 1, 4));
    EXPECT_TRUE(ClipToDecalBox(slope.PlacedAt(stretched), box).Indices.empty());
}

TEST(DecalClip, ABoxThatTouchesNothingGivesNothing)
{
    const Mesh wall = Wall(1.0f);
    for (const DecalBox& box : { DecalBox{ .Center = Vec3d(4, 0, 0) }, DecalBox{ .Center = Vec3d(0, 0, 0.6f) },
                                 DecalBox{ .Size = Vec3d(1, 0, 1) }, DecalBox{ .Center = Vec3d(NAN, 0, 0) } })
    {
        const DecalGeometry decal = ClipToDecalBox(wall.AtOrigin(), box);
        EXPECT_TRUE(decal.Vertices.empty());
        EXPECT_TRUE(decal.Indices.empty());
        EXPECT_FALSE(decal.Bounds.IsValid());
    }
}

TEST(DecalClip, AMirroredSurfaceShowsThePictureUnmirrored)
{
    Transform3f mirrored = Transform3f::Identity();
    mirrored.Position = Vec3d(3, 1, 0);
    mirrored.Scale = Vec3d(-2, 0.5f, 1);
    const DecalBox box{ .Center = Vec3d(3, 1, 0), .Size = Vec3d(1, 1, 1) };
    const DecalGeometry decal = ClipToDecalBox(Wall().PlacedAt(mirrored), box);

    EXPECT_NEAR(AreaOf(decal), 1.0f, 1.0e-4f) << "half as wide in the surface's own space, and twice as high";
    for (const StaticMeshVertex& vertex : decal.Vertices)
    {
        const Vec3d world = mirrored.TransformPoint(vertex.Position);
        EXPECT_NEAR(vertex.Uv0.X, world.X - 2.5f, 1.0e-5f);
        EXPECT_NEAR(vertex.Uv0.Y, 1.5f - world.Y, 1.0e-5f);
        EXPECT_GT(mirrored.TransformVector(TangentOf(vertex)).X, 0.0f) << "the tangent runs to the picture's right";
        EXPECT_EQ(vertex.Tangent.W, 1.0f) << "the mesh shader turns it over once more";
    }
}

TEST(DecalClip, TheCutTakesTheLightmapAndNormalBetweenItsEnds)
{
    Mesh curved = Wall(1.0f);
    for (StaticMeshVertex& vertex : curved.Vertices)
    {
        vertex.Normal = Vec3d(vertex.Position.X, 0, 1).Normalized();
        vertex.LightmapU = vertex.Position.X > 0.0f ? 50000 : 10000;
        vertex.LightmapV = vertex.Position.Y > 0.0f ? 200 : 65000;
    }
    const DecalGeometry decal = ClipToDecalBox(curved.AtOrigin(), { .Size = Vec3d(1, 1, 1) });
    ASSERT_FALSE(decal.Vertices.empty());
    for (const StaticMeshVertex& vertex : decal.Vertices)
    {
        EXPECT_NEAR(vertex.LightmapU, 30000.0f + 20000.0f * vertex.Position.X, 2.0f);
        EXPECT_NEAR(vertex.LightmapV, 32600.0f - 32400.0f * vertex.Position.Y, 2.0f);
        EXPECT_NEAR(vertex.Normal.Magnitude(), 1.0f, 1.0e-6f);
        EXPECT_NEAR(TangentOf(vertex).Dot(vertex.Normal), 0.0f, 1.0e-6f);
    }
}

TEST(DecalClip, TrianglesThatShareAnEdgeAreCutAtTheSamePoint)
{
    // A fan about one corner, so the box cuts every shared edge, each seen from both ends.
    Mesh fan;
    fan.Vertices.push_back({ .Position = Vec3d(0.13f, 0.07f, 0), .Normal = Vec3d(0, 0, 1) });
    constexpr std::uint32_t sides = 23;
    for (std::uint32_t side = 0; side < sides; ++side)
    {
        const float angle = 4.0f * kRightAngle * static_cast<float>(side) / sides;
        fan.Vertices.push_back({ .Position = Vec3d(3.1f * std::cos(angle), 2.7f * std::sin(angle), 0),
                                 .Normal = Vec3d(0, 0, 1) });
        fan.Indices.insert(fan.Indices.end(), { 0, 1 + side, 1 + (side + 1) % sides });
    }
    Transform3f far = Transform3f::Identity();
    far.Position = Vec3d(5000, 0, 5000);
    far.Rotation = Quatf::FromAxisAngle(Vec3d(1, 2, 3).Normalized(), 0.7f);
    const DecalBox box{ .Center = far.Position, .Rotation = far.Rotation, .Size = Vec3d(1.3f, 0.9f, 1) };
    const DecalGeometry decal = ClipToDecalBox(fan.PlacedAt(far), box);

    EXPECT_NEAR(AreaOf(decal), 1.3f * 0.9f, 1.0e-4f);
    for (const StaticMeshVertex& a : decal.Vertices)
        for (const StaticMeshVertex& b : decal.Vertices)
        {
            const bool near = Vec3d::Distance(a.Position, b.Position) < 1.0e-4f;
            EXPECT_TRUE(!near || a.Position == b.Position) << a.Position << " beside " << b.Position;
        }
}

#ifdef SENCHA_ENABLE_COOK
TEST(DecalClip, ItsTangentsAreThoseTheCookWouldGiveIt)
{
    for (const float mirror : { 1.0f, -1.0f })
    {
        Transform3f placed = Transform3f::Identity();
        placed.Scale = Vec3d(2.0f * mirror, 0.7f, 1);
        placed.Rotation = Quatf::FromAxisAngle(Vec3d(1, 1, 0).Normalized(), 0.6f);
        DecalGeometry decal = ClipToDecalBox(Wall().PlacedAt(placed), { .Size = Vec3d(1, 1, 3) });
        ASSERT_FALSE(decal.Vertices.empty());
        std::vector<StaticMeshVertex> cooked = decal.Vertices;
        std::vector<std::uint32_t> indices = decal.Indices;
        ASSERT_TRUE(GenerateSectionTangents(cooked, indices));
        for (std::size_t corner = 0; corner < indices.size(); ++corner)
        {
            const StaticMeshVertex& ours = decal.Vertices[decal.Indices[corner]];
            const StaticMeshVertex& theirs = cooked[indices[corner]];
            ExpectNear(TangentOf(ours), TangentOf(theirs), 1.0e-3f);
            EXPECT_EQ(ours.Tangent.W, theirs.Tangent.W);
        }
    }
}
#endif
