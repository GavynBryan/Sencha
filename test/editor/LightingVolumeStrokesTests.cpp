#include "WorkspaceFixture.h"

#include "overlay/LightingVolumeStrokes.h"

#include <render/IrradianceVolumeComponent.h>
#include <render/ReflectionVolumeComponent.h>

#include <algorithm>

namespace
{
constexpr std::size_t kEdgesOfABox = 12;
constexpr std::size_t kPointsOfACross = 6;

class LightingVolumeStrokesTest : public WorkspaceTest
{
protected:
    [[nodiscard]] LightingVolumeStrokes Strokes()
    {
        return StrokesOfLightingVolumes(Scene(), Workspace.Selection.GetSelection());
    }

    template <typename Volume>
    EntityId Place(const Vec3d& position, const Volume& volume)
    {
        const EntityId entity = Scene().CreateEntity(position);
        Scene().GetRegistry().Components.AddComponent<Volume>(entity, volume);
        return entity;
    }
};

Aabb3d BoundsOf(const std::vector<EditorLineSegment>& segments)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const EditorLineSegment& segment : segments)
    {
        bounds.ExpandToInclude(segment.A);
        bounds.ExpandToInclude(segment.B);
    }
    return bounds;
}
} // namespace

TEST_F(LightingVolumeStrokesTest, AReflectionVolumeIsDrawnUnturnedAndUnscaledRoundItsEntity)
{
    const EntityId entity = Place(Vec3d(10, 2, 0), ReflectionVolumeComponent{ .HalfExtents = Vec3d(4, 2, 3) });
    Transform3f transform = *Scene().TryGetLocalTransform(entity);
    transform.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f);
    transform.Scale = Vec3d(2, 2, 2);
    Scene().SetTransform(entity, transform);

    const LightingVolumeStrokes strokes = Strokes();
    EXPECT_EQ(strokes.Boxes.size(), kEdgesOfABox);
    EXPECT_EQ(BoundsOf(strokes.Boxes).Min, Vec3d(6, 0, -3));
    EXPECT_EQ(BoundsOf(strokes.Boxes).Max, Vec3d(14, 4, 3));
    EXPECT_TRUE(strokes.Marks.empty());
}

TEST_F(LightingVolumeStrokesTest, ASelectedReflectionVolumeMarksWhereItsRoomIsPicturedFrom)
{
    ReflectionVolumeComponent volume;
    volume.CaptureOffset = Vec3d(1, 0.5f, 0);
    SelectEntity(Place(Vec3d(10, 2, 0), volume));

    const LightingVolumeStrokes strokes = Strokes();
    ASSERT_EQ(strokes.Marks.size(), kPointsOfACross);
    EXPECT_EQ((strokes.Marks[0].Position + strokes.Marks[1].Position) * 0.5f, Vec3d(11, 2.5f, 0));
}

TEST_F(LightingVolumeStrokesTest, ASelectedIrradianceVolumeMarksItsProbes)
{
    const IrradianceVolumeComponent volume{ .HalfExtents = Vec3d(1, 1, 1), .CellSize = 1.0f };
    const EntityId entity = Place(Vec3d::Zero(), volume);
    EXPECT_EQ(Strokes().Boxes.size(), kEdgesOfABox);
    EXPECT_TRUE(Strokes().Marks.empty());

    SelectEntity(entity);
    constexpr std::size_t kProbes = 3 * 3 * 3;
    const std::vector<ColoredVertex> marks = Strokes().Marks;
    ASSERT_EQ(marks.size(), kProbes * kPointsOfACross);
    EXPECT_EQ((marks[0].Position + marks[1].Position) * 0.5f, Vec3d(-1, -1, -1)) << "the lattice starts in the corner";
}

TEST_F(LightingVolumeStrokesTest, AHiddenVolumeIsNotDrawn)
{
    const EntityId entity = Place(Vec3d::Zero(), ReflectionVolumeComponent{});
    Scene().SetEntityVisible(entity, false);
    EXPECT_TRUE(Strokes().Boxes.empty());
}
