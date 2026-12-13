// The Brush tool's Outline variant: corners clicked on a plane, closed by
// clicking the first one again or Enter, make a prism brush pending like any
// dragged primitive.

#include "WorkspaceFixture.h"

#include "brush/BrushMesh.h"
#include "document/tools/BrushTool.h"
#include "render/PreviewBuffer.h"
#include "tools/ToolRegistry.h"
#include "viewport/EditorViewport.h"
#include "viewport/ViewportProjection.h"
#include "workspace/WorkspaceInteractionRuntime.h"

#include <SDL3/SDL_keycode.h>

#include <gtest/gtest.h>

namespace
{
class BrushOutlineTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Tool().SelectVariant(Context(), 3);
        ASSERT_EQ(Tool().Creation.ActivePrimitive, BrushPrimitive::Outline);
    }

    [[nodiscard]] ToolContext& Context() { return *Workspace.Interaction.Context; }
    [[nodiscard]] BrushTool& Tool()
    {
        for (const std::unique_ptr<ITool>& tool : Workspace.Interaction.Tools->GetTools())
            if (tool != nullptr && tool->GetId() == "brush")
                return static_cast<BrushTool&>(*tool);
        ADD_FAILURE() << "brush tool not registered";
        std::abort();
    }

    [[nodiscard]] static EditorViewport TopViewport()
    {
        EditorViewport viewport;
        viewport.ApplyOrientation(ViewportOrientation::Top);
        viewport.Id = ViewportId{ 1 };
        viewport.RegionMin = Vec2d(0.0f, 0.0f);
        viewport.RegionMax = Vec2d(400.0f, 400.0f);
        return viewport;
    }

    void Click(Vec3d world)
    {
        const std::optional<ProjectedPoint> p = ViewportProjection(Top).WorldToPixel(world);
        ASSERT_TRUE(p.has_value());
        Tool().OnClick(Context(), Top, PointerEvent{ .Position = p->Pixel });
    }

    void Press(SDL_Keycode key) { Tool().OnKeyDown(Context(), KeyDownEvent{ key, {} }); }

    // An L on the floor, 4 across each way, its arms 2 wide: 12 square.
    void ClickL()
    {
        for (const Vec3d corner : { Vec3d{ 0, 0, 0 }, Vec3d{ 4, 0, 0 }, Vec3d{ 4, 0, 2 }, Vec3d{ 2, 0, 2 },
                                    Vec3d{ 2, 0, 4 }, Vec3d{ 0, 0, 4 } })
            Click(corner);
    }

    EditorViewport Top = TopViewport();
};
} // namespace

TEST_F(BrushOutlineTest, ClickingTheFirstCornerAgainClosesTheOutlineIntoAPendingPrism)
{
    ClickL();
    EXPECT_EQ(Tool().OutlineCorners().size(), 6u);
    EXPECT_TRUE(Context().Preview.GetMesh().has_value()) << "the corners so far are drawn";
    Click({ 0, 0, 0 });
    ASSERT_TRUE(Tool().HasPending());
    EXPECT_TRUE(Tool().OutlineCorners().empty());

    const EntityId brush = Workspace.Selection.GetPrimarySelection().Entity;
    const BrushMesh& mesh = *Scene().TryGetBrushMesh(brush);
    EXPECT_EQ(mesh.Faces.size(), 8u) << "two caps and six walls";
    EXPECT_TRUE(BrushIsClosed(mesh));
    const float height = Context().Grid.Spacing;
    EXPECT_NEAR(BrushSignedVolume(mesh), 12.0 * height, 1e-3) << "an L of 12 square, one cell tall, outward";
    const Aabb3d bounds = Scene().EvaluatedWorldBounds(brush).value_or(Aabb3d::Empty());
    EXPECT_NEAR(bounds.Min.X, 0.0f, 1e-4f);
    EXPECT_NEAR(bounds.Max.X, 4.0f, 1e-4f);
    EXPECT_NEAR(bounds.Min.Z, 0.0f, 1e-4f);
    EXPECT_NEAR(bounds.Max.Z, 4.0f, 1e-4f);

    Press(SDLK_RETURN);
    EXPECT_FALSE(Tool().HasPending());
    EXPECT_TRUE(Scene().HasEntity(brush));
    Commands.Undo();
    EXPECT_FALSE(Scene().HasEntity(brush));
}

TEST_F(BrushOutlineTest, EnterClosesBackspaceTakesACornerBackAndEscapeStartsOver)
{
    Click({ 0, 0, 0 });
    Click({ 2, 0, 0 });
    Press(SDLK_RETURN);
    EXPECT_FALSE(Tool().HasPending()) << "two corners are not an outline";
    Click({ 2, 0, 2 });
    Click({ 5, 0, 5 });
    Press(SDLK_BACKSPACE);
    EXPECT_EQ(Tool().OutlineCorners().size(), 3u);
    Press(SDLK_RETURN);
    ASSERT_TRUE(Tool().HasPending());
    const BrushMesh& triangle = *Scene().TryGetBrushMesh(Workspace.Selection.GetPrimarySelection().Entity);
    EXPECT_EQ(triangle.Faces.size(), 5u);
    Press(SDLK_ESCAPE);
    EXPECT_FALSE(Tool().HasPending());

    Click({ 0, 0, 0 });
    Click({ 2, 0, 0 });
    Press(SDLK_ESCAPE);
    EXPECT_TRUE(Tool().OutlineCorners().empty());
    EXPECT_FALSE(Context().Preview.GetMesh().has_value());
}

TEST_F(BrushOutlineTest, AnOutlineThatCrossesItselfOrIsALineIsNotClosed)
{
    for (const Vec3d corner : { Vec3d{ 0, 0, 0 }, Vec3d{ 2, 0, 2 }, Vec3d{ 2, 0, 0 }, Vec3d{ 0, 0, 2 } })
        Click(corner);
    Press(SDLK_RETURN);
    EXPECT_FALSE(Tool().HasPending());
    EXPECT_NE(Tool().Hint(Context()).find("crosses"), std::string::npos) << Tool().Hint(Context());
    Press(SDLK_ESCAPE);

    for (const Vec3d corner : { Vec3d{ 0, 0, 0 }, Vec3d{ 1, 0, 0 }, Vec3d{ 2, 0, 0 } })
        Click(corner);
    Press(SDLK_RETURN);
    EXPECT_FALSE(Tool().HasPending());
    EXPECT_NE(Tool().Hint(Context()).find("one line"), std::string::npos) << Tool().Hint(Context());
}

TEST_F(BrushOutlineTest, SwitchingToAnotherPrimitiveDropsTheCorners)
{
    Click({ 0, 0, 0 });
    Click({ 2, 0, 0 });
    Tool().SelectVariant(Context(), 0);
    EXPECT_TRUE(Tool().OutlineCorners().empty());
}
