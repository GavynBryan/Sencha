#include "render/ConeFans.h"
#include "render/LineShapes.h"
#include "render/ShapeFills.h"

#include <math/Angle.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
const Vec3d kCentre(1.0f, -2.0f, 3.0f);

std::vector<EditorLineSegment> CapsuleEdges(const Quatf& turn, float radius, float halfHeight)
{
    std::vector<EditorLineSegment> edges;
    AppendCapsuleEdges(edges, kCentre, turn, radius, halfHeight, Vec4{}, 1.0f);
    return edges;
}

// How far `point` is from the capsule's surface.
float OffSurface(Vec3d point, const Vec3d& axis, float radius, float halfHeight)
{
    const Vec3d offset = point - kCentre;
    const float along = std::clamp(offset.Dot(axis), -halfHeight, halfHeight);
    return std::abs((offset - axis * along).Magnitude() - radius);
}
} // namespace

TEST(LineShapes, ACapsulesEdgesLieOnItAndReachBothEndsHoweverItIsTurned)
{
    for (const Quatf& turn : { Quatf::Identity(), Quatf::FromAxisAngle(Vec3d(0.6f, 0.0f, 0.8f), ToRadians(70.0f)) })
    {
        const Vec3d axis = turn.RotateVector(Vec3d::Up());
        float highest = -1.0f;
        float lowest = 1.0f;
        for (const EditorLineSegment& edge : CapsuleEdges(turn, 0.4f, 0.9f))
            for (const Vec3d& end : { edge.A, edge.B })
            {
                EXPECT_NEAR(OffSurface(end, axis, 0.4f, 0.9f), 0.0f, 1e-4f);
                highest = std::max(highest, (end - kCentre).Dot(axis));
                lowest = std::min(lowest, (end - kCentre).Dot(axis));
            }
        EXPECT_NEAR(highest, 1.3f, 1e-4f);
        EXPECT_NEAR(lowest, -1.3f, 1e-4f);
    }
}

TEST(LineShapes, ACapsuleWithNoHeightIsASphereAndNoLineIsDrawnTwice)
{
    const std::vector<EditorLineSegment> edges = CapsuleEdges(Quatf::Identity(), 0.5f, 0.0f);
    ASSERT_FALSE(edges.empty());
    for (std::size_t i = 0; i < edges.size(); ++i)
    {
        EXPECT_NEAR((edges[i].A - kCentre).Magnitude(), 0.5f, 1e-4f);
        EXPECT_GT((edges[i].A - edges[i].B).Magnitude(), 1e-4f);
        for (std::size_t j = i + 1; j < edges.size(); ++j)
        {
            const Vec3d between = (edges[i].A + edges[i].B - edges[j].A - edges[j].B) * 0.5f;
            EXPECT_GT(between.Magnitude(), 1e-4f);
        }
    }
}

TEST(LineShapes, ABoxsEdgesEndExactlyOnItsCorners)
{
    const Aabb3d box = Aabb3d::FromMinMax(Vec3d(-0.1f, 0.3f, 7.7f), Vec3d(1.3f, 1000.1f, 7.9f));
    std::vector<EditorLineSegment> edges;
    AppendBoxEdges(edges, box, Vec4{}, 1.0f);
    ASSERT_EQ(edges.size(), 12u);
    for (const EditorLineSegment& edge : edges)
        for (const Vec3d& end : { edge.A, edge.B })
        {
            EXPECT_TRUE(end.X == box.Min.X || end.X == box.Max.X);
            EXPECT_TRUE(end.Y == box.Min.Y || end.Y == box.Max.Y);
            EXPECT_TRUE(end.Z == box.Min.Z || end.Z == box.Max.Z);
        }
}

TEST(ConeFans, AFanIsFlatAndReachesItsOwnWidthEitherWay)
{
    const WireCone cone{ .Apex = Vec3d(1.0f, 2.0f, 3.0f), .Axis = Vec3d::Up(), .Toward = Vec3d::Right(),
                         .Limit = { .Toward = 1.9f, .Across = 0.4f }, .Length = 2.0f };
    for (const ConeWidth width : { ConeWidth::Toward, ConeWidth::Across })
    {
        std::vector<EditorLineSegment> strokes;
        std::vector<ColoredVertex> fills;
        AppendConeFan(strokes, fills, cone, width, true, Vec4(1.0f, 1.0f, 1.0f, 1.0f), 1.0f);
        const Vec3d way = LeanWayOf(cone, width);
        float furthest = 0.0f;
        for (const ColoredVertex& corner : fills)
        {
            const Vec3d out = corner.Position - cone.Apex;
            EXPECT_NEAR(out.Dot(cone.Axis.Cross(way)), 0.0f, 1e-4f);
            if (out.Magnitude() > 0.5f * cone.Length)
                furthest = std::max(furthest, std::atan2(std::abs(out.Dot(way)), out.Dot(cone.Axis)));
        }
        EXPECT_NEAR(furthest, WidthOf(cone.Limit, width), 1e-3f);
        EXPECT_FALSE(strokes.empty());
    }
}
