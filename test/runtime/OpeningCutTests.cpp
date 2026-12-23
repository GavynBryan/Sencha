#include "LinkedViewTestScene.h"

#include <render/OpeningCut.h>
#include <render/RenderQueue.h>

#include <gtest/gtest.h>

#include <cmath>

using namespace LinkedViewTestScene;

// Which meshes an opening is cut out of, and how much of what lies in its plane the cut takes.
namespace
{
// The yaw from -Z that turns an aperture's front to face +Z.
constexpr float kFacesPlusZ = 180.0f;

// Two metres by three, facing +Z, its foot at y 0.
const ApertureFrame kOpening = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, kFacesPlusZ);

RenderQueueItem Box(const Vec3d& low, const Vec3d& high)
{
    RenderQueueItem item{};
    item.Mesh = StaticMeshHandle{ 1, 1 };
    item.Material = MaterialHandle{ 1, 1 };
    item.WorldBounds = Aabb3d(low, high);
    return item;
}

const RenderQueueItem kWall = Box(Vec3d{ -8.0f, -1.0f, -0.3f }, Vec3d{ 8.0f, 6.0f, 0.0f });

Vec3d Xyz(const Vec4& v)
{
    return Vec3d{ v.X, v.Y, v.Z };
}

// LiesInOpening in engine/shaders/mesh_material.glsli.
bool LiesInOpening(const OpeningCut& opening, const Vec3d& point, const Vec3d& facing)
{
    const Vec3d fromOrigin = point - Xyz(opening.Origin);
    const auto within = [&](const Vec4& axisAndHalfExtent) {
        return std::abs(fromOrigin.Dot(Xyz(axisAndHalfExtent))) <= axisAndHalfExtent.W;
    };
    return within(opening.NormalAndHalfThickness) && within(opening.RightAndHalfExtent)
        && within(opening.UpAndHalfExtent) && std::abs(facing.Dot(Xyz(opening.NormalAndHalfThickness))) > 0.5f;
}

// The half extents of the largest wall the margin allows for: its corners lie about 200 m from the
// origin, as PositionRoundingMetres takes a wall's to.
constexpr float kLargestWallHalfWidth = 190.0f;
constexpr float kLargestWallHalfHeight = 160.0f;

// A wall turned and tilted about a corner of its own, with an opening flat on its face, `distance`
// from the origin along X and Z.
struct TiltedWall
{
    Transform3f Placed;
    ApertureFrame Opening;

    TiltedWall(float distance, float yaw, float pitch)
        : Placed(Vec3d{ distance + 0.37f, 1.3f, -distance - 0.83f },
                 Quatf::FromAxisAngle(Vec3d::Up(), yaw) * Quatf::FromAxisAngle(Vec3d::Right(), pitch), Vec3d::One())
    {
        Opening.Origin = Placed.TransformPoint(Vec3d{ 3.1f, 2.7f, 0.0f });
        Opening.Normal = Placed.Rotation.RotateVector(Vec3d{ 0.0f, 0.0f, 1.0f });
        Opening.Right = Placed.Rotation.RotateVector(Vec3d::Right());
        Opening.Up = Placed.Rotation.RotateVector(Vec3d::Up());
        Opening.HalfExtents = Vec2d{ 1.0f, 1.3f };
    }

    // Where the face's corners, each rounded to a float, put a point of the face at (x, y) from
    // the opening's centre.
    [[nodiscard]] Vec3d OnTheFace(float x, float y) const
    {
        const Mat4 world = Placed.ToMat4();
        const auto corner = [&](float cornerX, float cornerY) {
            return Xyz(world * Vec4{ cornerX, cornerY, 0.0f, 1.0f });
        };
        const Vec3d foot = corner(-kLargestWallHalfWidth, -kLargestWallHalfHeight);
        const float along = (3.1f + x + kLargestWallHalfWidth) / (2.0f * kLargestWallHalfWidth);
        const float above = (2.7f + y + kLargestWallHalfHeight) / (2.0f * kLargestWallHalfHeight);
        return foot + (corner(kLargestWallHalfWidth, -kLargestWallHalfHeight) - foot) * along
             + (corner(-kLargestWallHalfWidth, kLargestWallHalfHeight) - foot) * above;
    }
};
} // namespace

TEST(OpeningCut, TouchesOnlyWhatReachesItsPlaneInsideItsRectangle)
{
    struct Case
    {
        const char* Name;
        RenderQueueItem Item;
        bool Cut;
    };
    RenderQueueItem half = kWall;
    half.ClipPlane = Plane::FromNormalAndPoint(kOpening.Normal, kOpening.Origin);
    const Case cases[] = {
        { "a wall whose face lies in the plane", kWall, true },
        { "a panel whose face reaches a third of the way across", Box({ -8.0f, 0.0f, -0.1f }, { -0.4f, 3.0f, 0.0f }), true },
        { "a wall a millimetre's hair in front", Box({ -8.0f, -1.0f, -0.3f }, { 8.0f, 6.0f, 0.0005f }), true },
        { "a decal a centimetre in front", Box({ -0.5f, 1.0f, 0.01f }, { 0.5f, 2.0f, 0.02f }), false },
        { "the back of a recess", Box({ -8.0f, -1.0f, -0.6f }, { 8.0f, 6.0f, -0.2f }), false },
        { "a frame around the rectangle", Box({ 1.0f, 0.0f, -0.2f }, { 1.4f, 3.0f, 0.2f }), false },
        { "the floor at its foot", Box({ -8.0f, -0.2f, -8.0f }, { 8.0f, 0.0f, 8.0f }), false },
        { "a half its own plane ends", half, false },
    };
    for (const Case& c : cases)
        for (const ShaderPassId pass :
             { ShaderPassId::ForwardOpaque, ShaderPassId::ForwardDecal, ShaderPassId::ForwardTransparent })
        {
            SCOPED_TRACE(c.Name);
            RenderQueue queue;
            RenderQueueItem added = c.Item;
            added.Pass = pass;
            queue.Add(added);
            EXPECT_TRUE(queue.CutAtOpening(kOpening));
            const RenderQueueItem& item = pass == ShaderPassId::ForwardOpaque  ? queue.Opaque()[0]
                                        : pass == ShaderPassId::ForwardDecal ? queue.Decals()[0]
                                                                             : queue.Transparent()[0];
            EXPECT_EQ(item.OpeningCutMask, c.Cut ? 1u : 0u);
            EXPECT_EQ(queue.OpeningCuts().size(), c.Cut ? 1u : 0u);
            EXPECT_EQ(queue.HasItemsDrawnInPart(), c.Cut || c.Item.ClipPlane.has_value());
        }
}

TEST(OpeningCut, AnUncutMeshKeepsItsSortKeyAndNeverDrawsInACutRun)
{
    RenderQueue queue;
    queue.Add(kWall);
    queue.Add(Box(Vec3d{ 20.0f, 0.0f, 0.0f }, Vec3d{ 21.0f, 1.0f, 1.0f }));
    const std::uint64_t whole = queue.Opaque()[1].SortKey;
    ASSERT_TRUE(queue.CutAtOpening(kOpening));
    queue.Sort();
    EXPECT_EQ(queue.Opaque()[1].SortKey, whole);
    EXPECT_NE(queue.Opaque()[0].SortKey, whole);
    EXPECT_EQ(queue.SortedOpaque().Runs.size(), 2u);

    queue.Reset();
    EXPECT_TRUE(queue.OpeningCuts().empty());
    EXPECT_FALSE(queue.HasItemsDrawnInPart());
}

TEST(OpeningCut, MeshesCutAtTheSameOpeningsShareARunAndOthersDoNot)
{
    const ApertureFrame beside = Aperture(Vec3d{ 4.0f, 1.5f, 0.0f }, kFacesPlusZ);
    RenderQueue queue;
    queue.Add(Box(Vec3d{ -2.0f, 0.0f, -0.3f }, Vec3d{ 6.0f, 3.0f, 0.0f }));
    queue.Add(Box(Vec3d{ -3.0f, 0.0f, -0.3f }, Vec3d{ 7.0f, 3.0f, 0.0f }));
    queue.Add(Box(Vec3d{ -3.0f, 0.0f, -0.3f }, Vec3d{ 2.0f, 3.0f, 0.0f }));
    ASSERT_TRUE(queue.CutAtOpening(kOpening));
    ASSERT_TRUE(queue.CutAtOpening(beside));
    queue.Sort();
    EXPECT_EQ(queue.Opaque()[0].OpeningCutMask, 0b11u);
    EXPECT_EQ(queue.Opaque()[1].OpeningCutMask, 0b11u);
    EXPECT_EQ(queue.Opaque()[2].OpeningCutMask, 0b01u);
    EXPECT_EQ(queue.SortedOpaque().Runs.size(), 2u);
}

TEST(OpeningCut, AQueueHoldsSixteenAndRefusesTheNextThatTouchesAMesh)
{
    RenderQueue queue;
    queue.Add(Box(Vec3d{ -1.0f, 0.0f, -0.3f }, Vec3d{ 100.0f, 3.0f, 0.0f }));
    const auto opening = [](std::uint32_t index) {
        return Aperture(Vec3d{ 3.0f * static_cast<float>(index), 1.5f, 0.0f }, kFacesPlusZ);
    };
    for (std::uint32_t index = 0; index < kMaxOpeningCuts; ++index)
        EXPECT_TRUE(queue.CutAtOpening(opening(index))) << index;
    EXPECT_EQ(queue.Opaque()[0].OpeningCutMask, 0xFFFFu);

    EXPECT_FALSE(queue.CutAtOpening(opening(kMaxOpeningCuts)));
    EXPECT_EQ(queue.Opaque()[0].OpeningCutMask, 0xFFFFu);
    EXPECT_EQ(queue.OpeningCuts().size(), kMaxOpeningCuts);
    EXPECT_TRUE(queue.CutAtOpening(Aperture(Vec3d{ 0.0f, 1.5f, -9.0f }, kFacesPlusZ))) << "it touches nothing, so it needs no cut";
}

// The wall, the opening and the surface are placed by different sums of rounded positions. Wall left
// inside the rectangle ties with the surface; wall cut where the surface does not reach shows the clear colour.
TEST(OpeningCut, CutsAllTheWallInsideAnOpeningAndNoneAtTheEdgeOfItsSurface)
{
    for (const float distance : { 0.0f, 212.0f, 1000.0f, 2000.0f, 4000.0f })
        for (int turn = 0; turn < 24; ++turn)
            for (const float pitch : { -0.71f, -0.23f, 0.31f, 0.87f })
            {
                SCOPED_TRACE(testing::Message() << distance << " m, turn " << turn << ", pitch " << pitch);
                const TiltedWall wall(distance, 0.07f + 0.2618f * static_cast<float>(turn), pitch);
                const OpeningCut cut = MakeOpeningCut(wall.Opening);
                const auto isCut = [&](float x, float y) {
                    return LiesInOpening(cut, wall.OnTheFace(x, y), wall.Opening.Normal);
                };
                const Vec2d opening = wall.Opening.HalfExtents;
                const Vec2d surface = SurfaceOverCut(wall.Opening).HalfExtents;
                for (const float x : { -1.0f, -0.6f, 0.0f, 0.7f, 1.0f })
                    for (const float y : { -1.0f, -0.4f, 0.0f, 0.9f, 1.0f })
                        EXPECT_TRUE(isCut(x * opening.X, y * opening.Y)) << x << "," << y;
                for (const float along : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
                    for (const float side : { -1.0f, 1.0f })
                    {
                        EXPECT_FALSE(isCut(side * surface.X, along * surface.Y)) << side << "," << along;
                        EXPECT_FALSE(isCut(along * surface.X, side * surface.Y)) << along << "," << side;
                    }
            }
}

TEST(OpeningCut, LeavesAFaceThatOnlyEndsOnThePlane)
{
    const OpeningCut cut = MakeOpeningCut(kOpening);
    const Vec3d foot = kOpening.Origin - kOpening.Up * kOpening.HalfExtents.Y;
    const Vec3d side = kOpening.Origin + kOpening.Right * kOpening.HalfExtents.X;
    EXPECT_TRUE(LiesInOpening(cut, foot, kOpening.Normal));
    EXPECT_TRUE(LiesInOpening(cut, side, kOpening.Normal * -1.0f));
    EXPECT_FALSE(LiesInOpening(cut, foot, kOpening.Up)) << "the floor";
    EXPECT_FALSE(LiesInOpening(cut, side, kOpening.Right)) << "a jamb";
    EXPECT_FALSE(LiesInOpening(cut, kOpening.Origin + kOpening.Normal * 0.01f, kOpening.Normal)) << "a decal";
}
