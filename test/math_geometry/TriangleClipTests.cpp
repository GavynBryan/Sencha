#include <gtest/gtest.h>

#include <math/Angle.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/TriangleClip.h>

#include <string>
#include <vector>

namespace
{
    constexpr float kArea = 1.0e-4f;
    constexpr float kFlush = 0.01f;

    float Area(const std::vector<Vec3d>& triangles)
    {
        float area = 0.0f;
        for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
            area += 0.5f
                * (triangles[first + 1] - triangles[first]).Cross(triangles[first + 2] - triangles[first]).Magnitude();
        return area;
    }

    // A point given in an aperture's right, up and front-normal coordinates.
    struct Local
    {
        float X;
        float Y;
        float D;
    };

    Vec3d At(const ApertureFrame& frame, Local point)
    {
        return frame.Origin + frame.Right * point.X + frame.Up * point.Y + frame.Normal * point.D;
    }

    bool InRemovedRegion(const ApertureFrame& frame, const Vec3d& point)
    {
        const Vec2d lateral = ApertureCoordinates(frame, point);
        constexpr float inset = 1.0e-3f;
        return ApertureSignedDistance(frame, point) < -inset && std::abs(lateral.X) < frame.HalfExtents.X - inset
            && std::abs(lateral.Y) < frame.HalfExtents.Y - inset;
    }

    ApertureFrame TurnedFrame()
    {
        const Transform3f pose{ Vec3d{ 40.0f, 1.5f, -7.0f }, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)),
                                Vec3d::One() };
        return MakeApertureFrame(pose, Vec2d{ 1.0f, 1.0f });
    }

    ApertureCut CutOf(const ApertureFrame& frame)
    {
        return { .Opening = frame, .WallOpening = frame, .Flush = kFlush, .OnASide = ApertureStandOff(frame) };
    }

    ApertureFrame SquareFrame() { return MakeApertureFrame(Transform3f::Identity(), Vec2d{ 1.0f, 1.0f }); }
}

// The aperture is 2 x 2 m. Each triangle is given in its local coordinates; the
// area kept is the triangle's area outside the removed prism.
TEST(CutTrianglesAtAperture, KeepsExactlyWhatLiesOutsideThePrismAndWhatStandsClearInFront)
{
    struct Case
    {
        std::string Name;
        Local A, B, C;
        float Kept;
    };
    const Case cases[] = {
        { "wholly in front", { -0.5f, -0.5f, 1.0f }, { 0.5f, -0.5f, 1.0f }, { 0.0f, 0.5f, 1.0f }, 0.5f },
        { "wholly in the prism", { -0.5f, -0.5f, -0.5f }, { 0.5f, -0.5f, -0.2f }, { 0.0f, 0.5f, -0.3f }, 0.0f },
        { "across the plane", { 0.0f, -0.5f, -1.0f }, { 0.0f, 0.5f, -1.0f }, { 0.0f, 0.0f, 1.0f }, 0.25f },
        { "across a rectangle edge", { 0.0f, -0.5f, -0.5f }, { 2.0f, -0.5f, -0.5f }, { 2.0f, 0.5f, -0.5f }, 0.75f },
        { "across a corner", { 0.0f, 0.0f, -0.5f }, { 2.0f, 0.0f, -0.5f }, { 0.0f, 2.0f, -0.5f }, 1.0f },
        { "a wall behind, wider than the rectangle", { -3.0f, -3.0f, -0.1f }, { 9.0f, -3.0f, -0.1f },
          { -3.0f, 9.0f, -0.1f }, 72.0f - 4.0f },
        { "on the plane, inside the rectangle", { -0.5f, -0.5f, 0.0f }, { 0.5f, -0.5f, 0.0f }, { 0.0f, 0.5f, 0.0f },
          0.0f },
        { "a wall on the plane, wider than the rectangle", { -3.0f, -3.0f, 0.0f }, { 9.0f, -3.0f, 0.0f },
          { -3.0f, 9.0f, 0.0f }, 72.0f - 4.0f },
        { "a leaning wall, never past the flush depth inside", { -2.0f, -2.0f, -0.009f }, { 4.0f, -2.0f, 0.027f },
          { -2.0f, 4.0f, -0.009f }, (18.0f - 4.0f) * std::hypot(1.0f, 0.006f) },
        { "a trim just past the flush depth", { -0.5f, -0.5f, 0.011f }, { 0.5f, -0.5f, 0.011f },
          { 0.0f, 0.5f, 0.011f }, 0.5f },
        { "a floor through the plane, kept up to it", { 0.0f, 0.0f, -1.0f }, { 0.5f, 0.0f, -1.0f },
          { 0.0f, 0.0f, 1.0f }, 0.0625f * 2.0f },
        { "an end face reaching out by less than the flush depth", { 0.0f, -0.5f, 0.005f }, { 0.0f, 0.5f, 0.005f },
          { 0.0f, 0.0f, -1.0f }, 0.0f },
        { "on a side of the prism, behind the plane", { 1.0f, -0.5f, -0.2f }, { 1.0f, 0.5f, -0.2f },
          { 1.0f, 0.0f, -1.2f }, 0.0f },
        { "behind the plane, beside the rectangle", { 1.5f, -0.5f, -0.5f }, { 2.5f, -0.5f, -0.5f },
          { 2.0f, 0.5f, -0.5f }, 0.5f },
    };
    for (const ApertureFrame& frame : { SquareFrame(), TurnedFrame() })
        for (const Case& test : cases)
        {
            const std::vector<Vec3d> triangle{ At(frame, test.A), At(frame, test.B), At(frame, test.C) };
            const std::vector<Vec3d> kept = CutTrianglesAtAperture(triangle, CutOf(frame));
            ASSERT_EQ(kept.size() % 3, 0u) << test.Name;
            EXPECT_NEAR(Area(kept), test.Kept, kArea) << test.Name << ": nothing lost or doubled";
            for (std::size_t first = 0; first + 2 < kept.size(); first += 3)
            {
                const Vec3d centroid = (kept[first] + kept[first + 1] + kept[first + 2]) / 3.0f;
                EXPECT_FALSE(InRemovedRegion(frame, centroid)) << test.Name << ": a piece was left in the prism";
            }
        }
}

TEST(CutTrianglesAtAperture, ConservesTheAreaOfEveryTriangleOutsideThePrism)
{
    const ApertureFrame frame = TurnedFrame();
    // A fan of triangles about the rectangle's corner, each crossing the plane and a side.
    std::vector<Vec3d> triangles;
    for (int step = 0; step < 8; ++step)
    {
        const float angle = ToRadians(45.0f * static_cast<float>(step));
        const float next = ToRadians(45.0f * static_cast<float>(step + 1));
        triangles.push_back(At(frame, { 1.0f, 1.0f, 0.0f }));
        triangles.push_back(At(frame, { 1.0f + 1.5f * std::cos(angle), 1.0f + 1.5f * std::sin(angle), -0.75f }));
        triangles.push_back(At(frame, { 1.0f + 1.5f * std::cos(next), 1.0f + 1.5f * std::sin(next), 0.75f }));
    }
    const std::vector<Vec3d> kept = CutTrianglesAtAperture(triangles, CutOf(frame));

    // Each triangle on its own gives the same pieces as in the list.
    float separately = 0.0f;
    for (std::size_t first = 0; first < triangles.size(); first += 3)
        separately += Area(CutTrianglesAtAperture(std::span(triangles).subspan(first, 3), CutOf(frame)));
    EXPECT_NEAR(Area(kept), separately, kArea);
    EXPECT_LT(Area(kept), Area(triangles)) << "some of the fan lies in the prism";
    EXPECT_GT(Area(kept), 0.5f * Area(triangles)) << "most of it does not";
}

TEST(ClipTriangles, KeepsThePartsOnAPlanesFront)
{
    const Plane plane = Plane::FromNormalAndPoint(Vec3d::Up(), Vec3d{ 0.0f, 1.0f, 0.0f });
    struct Case
    {
        std::string Name;
        Vec3d A, B, C;
        float Kept;
    };
    const Case cases[] = {
        { "wholly in front", { 0, 2, 0 }, { 1, 2, 0 }, { 0, 3, 0 }, 0.5f },
        { "wholly behind", { 0, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, 0.0f },
        { "across", { 0, 0, 0 }, { 2, 0, 0 }, { 0, 2, 0 }, 0.5f },
        { "on the plane", { 0, 1, 0 }, { 1, 1, 0 }, { 0, 1, 1 }, 0.5f },
        { "touching it with one corner from behind", { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 }, 0.0f },
    };
    for (const Case& test : cases)
    {
        const std::vector<Vec3d> kept = ClipTriangles(std::vector<Vec3d>{ test.A, test.B, test.C }, plane);
        EXPECT_NEAR(Area(kept), test.Kept, kArea) << test.Name;
    }
}

TEST(ClipTrianglesClearOf, DropsWhatComesNoFartherThanTheFlushDepth)
{
    const Plane plane = Plane::FromNormalAndPoint(Vec3d::Up(), Vec3d::Zero());
    const auto standingTo = [](float height) {
        return std::vector<Vec3d>{ Vec3d(0.0f, -1.0f, 0.0f), Vec3d(1.0f, -1.0f, 0.0f), Vec3d(0.0f, height, 0.0f) };
    };
    EXPECT_TRUE(ClipTrianglesClearOf(standingTo(0.009f), plane, kFlush).empty());
    const std::vector<Vec3d> taller = ClipTrianglesClearOf(standingTo(1.0f), plane, kFlush);
    EXPECT_NEAR(Area(taller), 0.25f, kArea) << "kept down to the plane, not to the flush depth";
}

TEST(ClipTriangles, KeepsThePartsInsideABox)
{
    const Aabb3d box(Vec3d{ -1, -1, -1 }, Vec3d{ 1, 1, 1 });
    const std::vector<Vec3d> floor{ Vec3d{ -5, 0, -5 }, Vec3d{ 5, 0, -5 }, Vec3d{ 5, 0, 5 },
                                    Vec3d{ -5, 0, -5 }, Vec3d{ 5, 0, 5 }, Vec3d{ -5, 0, 5 } };
    EXPECT_NEAR(Area(ClipTriangles(floor, box)), 4.0f, kArea) << "the box's 2 x 2 m section of a floor";
    const std::vector<Vec3d> above{ Vec3d{ -5, 2, -5 }, Vec3d{ 5, 2, -5 }, Vec3d{ 5, 2, 5 } };
    EXPECT_TRUE(ClipTriangles(above, box).empty());
}
