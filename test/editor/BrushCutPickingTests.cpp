// Picking edges and vertices of brushes a cut reshapes: an element picked is
// the record's own, so the drag that follows moves what was clicked; and where
// two brushes' edges lie on one line, the body being edited keeps its edge.

#include "WorkspaceFixture.h"

#include "brush/BrushOps.h"
#include "viewport/EditorViewport.h"
#include "viewport/Picking.h"
#include "viewport/ViewportProjection.h"

#include <cmath>
#include <numbers>

namespace
{
class BrushCutPickingTest : public WorkspaceTest
{
protected:
    [[nodiscard]] static EditorViewport TopViewport()
    {
        EditorViewport viewport;
        viewport.ApplyOrientation(ViewportOrientation::Top);
        viewport.Id = ViewportId{ 1 };
        viewport.RegionMin = Vec2d(0.0f, 0.0f);
        viewport.RegionMax = Vec2d(400.0f, 400.0f);
        return viewport;
    }

    [[nodiscard]] static Vec2d PixelOf(const EditorViewport& viewport, Vec3d world)
    {
        const std::optional<ProjectedPoint> p = ViewportProjection(viewport).WorldToPixel(world);
        EXPECT_TRUE(p.has_value());
        return p.has_value() ? p->Pixel : Vec2d{};
    }

    [[nodiscard]] EntityId AddCutter(Vec3d position, Vec3d halfExtents)
    {
        BrushModifier subtract;
        subtract.Params = SubtractModifier{};
        const EntityId cutter = Scene().CreateBrushFromMesh(Transform3f::Translation(position), BrushOps::MakeBox(halfExtents), { subtract });
        Scene().RefreshDerivedTransforms();
        return cutter;
    }

    [[nodiscard]] SelectableRef PickEdge(Vec3d world, EntityId prefer = {})
    {
        const EditorViewport top = TopViewport();
        return Workspace.Picking.Pick(top, PixelOf(top, world), Scene(),
                                      BrushPickRequest{ .Mode = BrushPickMode::EdgeOnly, .Prefer = prefer });
    }

    [[nodiscard]] Vec3d WorldVertex(EntityId brush, std::uint32_t vertex)
    {
        return Scene().TryGetWorldTransform(brush)->TransformPoint(Scene().TryGetBrushMesh(brush)->Vertices[vertex].Position);
    }
};

bool Near(Vec3d a, Vec3d b) { return (a - b).Magnitude() < 1e-4f; }
}

// A wall 4 wide and 3 high seen face-on from above, a doorway cut through it.
TEST_F(BrushCutPickingTest, AnEdgePickedOnACutWallIsTheRecordsEdgeAndItsDragMovesIt)
{
    const EntityId wall = AddBrush({ 0, 0, 0 }, { 2, 0.125f, 1.5f });
    (void)AddCutter({ 0, 0, 0 }, { 0.5f, 0.5f, 1 });

    const SelectableRef picked = PickEdge({ 1, 0.125f, 1.5f });
    ASSERT_TRUE(picked.IsEdge());
    ASSERT_EQ(picked.Entity, wall);
    const BrushMesh& authored = *Scene().TryGetBrushMesh(wall);
    const std::vector<std::array<std::uint32_t, 2>> pairs = BrushEdgePairs(authored);
    ASSERT_LT(picked.ElementId, pairs.size());
    const auto [a, b] = pairs[picked.ElementId];
    const Vec3d along = WorldVertex(wall, a);
    const Vec3d to = WorldVertex(wall, b);
    EXPECT_NEAR(along.Z, 1.5f, 1e-4f);
    EXPECT_NEAR(to.Z, 1.5f, 1e-4f);
    EXPECT_NEAR(std::abs(along.X - to.X), 4.0f, 1e-4f) << "the wall's whole top edge, not a piece of the cut";

    const std::optional<BrushMesh> moved = Workspace.MeshEdit.TranslateElements(
        authored, *Scene().TryGetWorldTransform(wall), std::span(&picked, 1), MeshElementKind::Edge,
        { 0, 0, 0.5f }, /*validate*/ true);
    ASSERT_TRUE(moved.has_value());
    for (std::uint32_t v = 0; v < authored.Vertices.size(); ++v)
    {
        const bool endpoint = v == a || v == b;
        EXPECT_EQ(!Near(moved->Vertices[v].Position, authored.Vertices[v].Position), endpoint) << "vertex " << v;
    }
}

TEST_F(BrushCutPickingTest, AVertexPickedOnACutWallIsTheRecordsCorner)
{
    const EntityId wall = AddBrush({ 0, 0, 0 }, { 2, 0.125f, 1.5f });
    (void)AddCutter({ 0, 0, 0 }, { 0.5f, 0.5f, 1 });

    const EditorViewport top = TopViewport();
    const SelectableRef picked = Workspace.Picking.Pick(top, PixelOf(top, { 2, 0.125f, 1.5f }), Scene(),
                                                        BrushPickRequest{ .Mode = BrushPickMode::VertexOnly });
    ASSERT_TRUE(picked.IsVertex());
    ASSERT_EQ(picked.Entity, wall);
    ASSERT_LT(picked.ElementId, Scene().TryGetBrushMesh(wall)->Vertices.size());
    const Vec3d corner = WorldVertex(wall, picked.ElementId);
    EXPECT_NEAR(corner.X, 2.0f, 1e-4f);
    EXPECT_NEAR(corner.Z, 1.5f, 1e-4f);
}

// A doorway cutter drawn on the wall's top, its bottom edges on the wall's top edges.
TEST_F(BrushCutPickingTest, EdgesOnOneLineGoToTheBodyBeingEdited)
{
    const EntityId wall = AddBrush({ 0, 0, 0 }, { 2, 0.125f, 1.5f });
    const EntityId cutter = AddCutter({ 0, 0, 1.75f }, { 0.5f, 0.125f, 0.25f });

    EXPECT_EQ(PickEdge({ 0, 0.125f, 1.5f }, wall).Entity, wall);
    EXPECT_EQ(PickEdge({ 0, 0.125f, 1.5f }, cutter).Entity, cutter);
}

// A long slab turned 30 degrees about the view's vertical: one end rises
// towards the camera while, under the cursor, it lies below a level slab.
TEST_F(BrushCutPickingTest, EdgesEquallyNearTheCursorGoToTheOneInFrontUnderIt)
{
    const Quatf turned = Quatf::FromAxisAngle(Vec3d{ 0, 0, 1 }, -std::numbers::pi_v<float> / 6.0f);
    (void)Scene().CreateBrushFromMesh(Transform3f({ 0, 0, 0 }, turned, Vec3d::One()), BrushOps::MakeBox({ 3, 0.1f, 0.5f }));
    const EntityId level = AddBrush({ 1.5f, 0, 0 }, { 1, 0.1f, 0.5f });
    Scene().RefreshDerivedTransforms();

    EXPECT_EQ(PickEdge({ 2, 0.1f, 0.5f }).Entity, level);
}
