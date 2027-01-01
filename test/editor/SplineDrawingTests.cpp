// A spline drawn and bent by hand in a view from above.

#include "ViewGestureFixture.h"

#include "authoring/EditorComponentAdapter.h"
#include "document/SplineAuthoring.h"
#include "editmodes/ManipulatorSession.h"
#include "editmodes/PointDrag.h"
#include "interaction/InteractionHost.h"
#include "overlay/EditorOverlayState.h"
#include "properties/PropertyTree.h"
#include "tools/ToolContext.h"

#include <zone/ContentRiskRecord.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float kNear = 2e-3f;

class SplineDrawingTest : public ViewGestureTest
{
protected:
    void SetUp() override
    {
        ViewGestureTest::SetUp();
        Workspace.Grid.Spacing = 1.0f;
        Take("spline");
    }

    void Take(const char* tool) { ASSERT_TRUE(Workspace.Interaction.Tools->Activate(tool)); }
    void Key(SDL_Keycode key) { (void)Router.Route(KeyDownEvent{ .Key = key, .Modifiers = {} }); }

    void Click(Vec3d world, ModifierFlags modifiers = {})
    {
        Move(world);
        (void)Router.Route(PointerDownEvent{
            .Position = PixelOf(world), .Button = MouseButton::Left, .Modifiers = modifiers, .Viewport = View });
        (void)Router.Route(
            PointerUpEvent{ .Position = PixelOf(world), .Button = MouseButton::Left, .Modifiers = modifiers, .Viewport = View });
    }
    void DragHeld(Vec3d from, Vec3d to, ModifierFlags modifiers = {})
    {
        Move(from);
        Press(from);
        (void)Router.Route(PointerMoveEvent{ .Position = PixelOf(to), .Delta = {}, .Modifiers = modifiers, .Viewport = View });
    }
    void Drag(Vec3d from, Vec3d to, ModifierFlags modifiers = {})
    {
        DragHeld(from, to, modifiers);
        (void)Router.Route(
            PointerUpEvent{ .Position = PixelOf(to), .Button = MouseButton::Left, .Modifiers = modifiers, .Viewport = View });
    }

    EntityId Selected() { return Workspace.Selection.GetPrimarySelection().Entity; }
    SplineForm Drawn() { return SplineFormOf(Scene().GetRegistry().Components, Selected()).value_or(SplineForm{}); }
    Vec3d WorldOf(const Vec3d& local) { return Scene().TryGetWorldTransform(Selected())->TransformPoint(local); }
    void ExpectPoint(std::size_t knot, const Vec3d& world)
    {
        ASSERT_LT(knot, Drawn().Knots.size());
        const Vec3d at = WorldOf(Drawn().Knots[knot].Position);
        EXPECT_LE((at - world).Magnitude(), kNear) << at.X << ", " << at.Y << ", " << at.Z;
    }
    void DrawCorner()
    {
        Click(Vec3d(0, 0, 0));
        Click(Vec3d(4, 0, 0));
        Click(Vec3d(4, 0, 4));
        ASSERT_EQ(Drawn().Knots.size(), 3u);
    }
};
} // namespace

TEST_F(SplineDrawingTest, EachClickAddsAPointOnTheGridAndEachIsOneStep)
{
    Click(Vec3d(1.1f, 0, 0.9f));
    const EntityId spline = Selected();
    ASSERT_TRUE(spline.IsValid());
    Click(Vec3d(3.9f, 0, 1.1f));
    Click(Vec3d(4.1f, 0, 4.0f));
    EXPECT_EQ(Selected(), spline);
    ExpectPoint(0, Vec3d(1, 0, 1));
    ExpectPoint(1, Vec3d(4, 0, 1));
    ExpectPoint(2, Vec3d(4, 0, 4));
    EXPECT_NE(Drawn().Knots[1].Leave, Vec3d::Zero()) << "smooth until it is told not to be";

    Commands.Undo();
    EXPECT_EQ(Drawn().Knots.size(), 2u);
    EXPECT_EQ(Drawn().Knots[1].Leave, Vec3d::Zero());
    Commands.Undo();
    EXPECT_EQ(Drawn().Knots.size(), 1u);
    Commands.Undo();
    EXPECT_FALSE(Scene().GetRegistry().Components.IsAlive(spline));
}

TEST_F(SplineDrawingTest, EnterBeginsAnotherAndBackspaceTakesTheLastPoint)
{
    DrawCorner();
    const EntityId first = Selected();
    Key(SDLK_BACKSPACE);
    EXPECT_EQ(Drawn().Knots.size(), 2u);
    Key(SDLK_RETURN);
    EXPECT_FALSE(Selected().IsValid());
    Click(Vec3d(-4, 0, -4));
    EXPECT_NE(Selected(), first);
    EXPECT_EQ(Drawn().Knots.size(), 1u);
}

TEST_F(SplineDrawingTest, AClickOnItsLinePutsAPointThere)
{
    DrawCorner();
    const SplineForm before = Drawn();
    Click(WorldOf(SplineStretchAt(before, 0).PointAt(0.5f)));
    ASSERT_EQ(Drawn().Knots.size(), 4u);
    EXPECT_EQ(Drawn().Knots[0].Position, before.Knots[0].Position);
    EXPECT_EQ(Drawn().Knots[2].Position, before.Knots[1].Position);
    EXPECT_LE((Drawn().Knots[1].Position - SplineStretchAt(before, 0).PointAt(0.5f)).Magnitude(), 0.05f);
}

TEST_F(SplineDrawingTest, APointIsDraggedOverTheGridAndEscapePutsItBack)
{
    DrawCorner();
    Drag(Vec3d(4, 0, 4), Vec3d(6.2f, 0, 2.9f));
    ExpectPoint(2, Vec3d(6, 0, 3));
    Commands.Undo();
    ExpectPoint(2, Vec3d(4, 0, 4));
    Commands.Redo();
    ExpectPoint(2, Vec3d(6, 0, 3));

    const SplineForm before = Drawn();
    DragHeld(Vec3d(6, 0, 3), Vec3d(1, 0, 6));
    EXPECT_NE(Drawn(), before);
    Escape();
    EXPECT_EQ(Drawn(), before);
    EXPECT_FALSE(Commands.HasPendingEdit());
}

TEST_F(SplineDrawingTest, APointIsDraggedInTheSelectToolToo)
{
    DrawCorner();
    Take("select");
    Drag(Vec3d(4, 0, 4), Vec3d(2, 0, 5));
    ExpectPoint(2, Vec3d(2, 0, 5));
}

TEST_F(SplineDrawingTest, AHandleIsPulledFromAStraightPointAndBringsTheOtherAlongUnlessAltIsHeld)
{
    (void)Workspace.Interaction.Tools->GetActiveTool()->SetParameter(*Workspace.Interaction.Context, "smooth", "false");
    Click(Vec3d(0, 0, 0));
    Click(Vec3d(3, 0, 0));
    Click(Vec3d(3, 0, 3));
    Drag(Vec3d(3, 0, 1), Vec3d(5, 0, 1));
    EXPECT_LE((Drawn().Knots[1].Leave - Vec3d(2, 0, 1)).Magnitude(), kNear);
    EXPECT_LT(Drawn().Knots[1].Arrive.X, -0.5f);
    Commands.Undo();
    Drag(Vec3d(3, 0, 1), Vec3d(5, 0, 1), { .Alt = true });
    EXPECT_EQ(Drawn().Knots[1].Arrive, Vec3d::Zero());
}

TEST_F(SplineDrawingTest, CtrlAndAClickRemovesAPointAndAPlainClickOnOneDoesNothing)
{
    DrawCorner();
    const SplineForm before = Drawn();
    Click(Vec3d(4, 0, 0));
    EXPECT_EQ(Drawn(), before);
    Click(Vec3d(4, 0, 0), { .Ctrl = true });
    ASSERT_EQ(Drawn().Knots.size(), 2u);
    ExpectPoint(1, Vec3d(4, 0, 4));
    Commands.Undo();
    EXPECT_EQ(Drawn(), before);
}

TEST_F(SplineDrawingTest, ItsPointsFollowATurnedAndMovedEntity)
{
    DrawCorner();
    Transform3f pose = Transform3f::Translation(Vec3d(-3, 0, 1));
    pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f);
    Scene().SetWorldTransform(Selected(), pose);
    const Vec3d last = WorldOf(Drawn().Knots[2].Position);
    Drag(last, last + Vec3d(1, 0, 0));
    ExpectPoint(2, last + Vec3d(1, 0, 0));
    const Vec3d next = last + Vec3d(3, 0, 1);
    Click(next);
    ExpectPoint(3, next);
}

TEST_F(SplineDrawingTest, AClickOnItsLineSelectsIt)
{
    DrawCorner();
    const EntityId spline = Selected();
    const Vec3d on = WorldOf(SplineStretchAt(Drawn(), 0).PointAt(0.5f));
    Key(SDLK_RETURN);
    Take("select");
    Click(on + Vec3d(0, 0, 3));
    EXPECT_NE(Selected(), spline);
    Click(on);
    EXPECT_EQ(Selected(), spline);
}

TEST_F(SplineDrawingTest, WhatAClickWouldDoIsShownAndGoesWithTheTool)
{
    DrawCorner();
    Move(Vec3d(0, 0, 6));
    EXPECT_FALSE(Workspace.Interaction.Overlay.Segments.empty());
    EXPECT_EQ(Workspace.Interaction.Overlay.PointHandles.size(), 1u);
    EXPECT_EQ(Drawn().Knots.size(), 3u);
    Take("select");
    EXPECT_TRUE(Workspace.Interaction.Overlay.Segments.empty());
    EXPECT_TRUE(Workspace.Interaction.Overlay.PointHandles.empty());
}

TEST_F(SplineDrawingTest, HeightIsAddedToWhatIsClicked)
{
    ITool& tool = *Workspace.Interaction.Tools->GetActiveTool();
    ASSERT_EQ(tool.SetParameter(*Workspace.Interaction.Context, "height", "2.5"), PropertyEditResult::Applied);
    Click(Vec3d(1, 0, 1));
    ExpectPoint(0, Vec3d(1, 2.5f, 1));
    EXPECT_EQ(tool.SetParameter(*Workspace.Interaction.Context, "height", "high"), PropertyEditResult::Refused);
}

TEST_F(SplineDrawingTest, ClosingItFromTheToolIsOneStep)
{
    DrawCorner();
    ITool& tool = *Workspace.Interaction.Tools->GetActiveTool();
    ASSERT_EQ(tool.SetParameter(*Workspace.Interaction.Context, "closed", "true"), PropertyEditResult::Applied);
    EXPECT_TRUE(Drawn().Closed);
    Commands.Undo();
    EXPECT_FALSE(Drawn().Closed);
}

TEST_F(SplineDrawingTest, OneThroughAPortalIsWarnedOfAndOneBesideItIsNot)
{
    const auto warned = [&] {
        Workspace.World.Revalidate();
        return std::ranges::count(Workspace.World.ValidationRecords(), "spline.through_portal", &ContentRiskRecord::RuleId);
    };
    DrawCorner();
    const EntityId portal = Scene().CreateEntity(
        Transform3f(Vec3d(2, 0, 0), Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f), Vec3d::One()), "Portal");
    Scene().GetRegistry().Components.AddComponent(portal, LinkAperture{});
    Scene().RefreshDerivedTransforms();
    EXPECT_EQ(warned(), 1);
    Scene().SetWorldTransform(portal, Transform3f::Translation(Vec3d(0, 0, 40)));
    Scene().RefreshDerivedTransforms();
    EXPECT_EQ(warned(), 0);
}

TEST_F(SplineDrawingTest, KeysDoNothingToASplineWhileItsPointIsHeld)
{
    DrawCorner();
    const EntityId spline = Selected();
    DragHeld(Vec3d(4, 0, 4), Vec3d(7, 0, 4));
    Key(SDLK_BACKSPACE);
    Key(SDLK_RETURN);
    EXPECT_EQ(Selected(), spline);
    EXPECT_EQ(Drawn().Knots.size(), 3u);
    Release(Vec3d(7, 0, 4));
    ExpectPoint(2, Vec3d(7, 0, 4));
    Commands.Undo();
    ExpectPoint(2, Vec3d(4, 0, 4));
    Commands.Undo();
    EXPECT_EQ(Drawn().Knots.size(), 2u);
}

TEST_F(SplineDrawingTest, AnUndoBetweenThePressAndTheFirstMoveEndsTheDrag)
{
    DrawCorner();
    Move(Vec3d(4, 0, 4));
    Press(Vec3d(4, 0, 4));
    Commands.Undo();
    Move(Vec3d(7, 0, 4));
    Release(Vec3d(7, 0, 4));
    ExpectPoint(2, Vec3d(4, 0, 4));
}

TEST_F(SplineDrawingTest, APressAloneLeavesWhatIsStagedAndAMoveEndsIt)
{
    DrawCorner();
    bool staged = true;
    Commands.OpenPendingEdit([&] { staged = false; });
    Click(Vec3d(4, 0, 4));
    EXPECT_TRUE(staged);
    EXPECT_TRUE(Commands.HasPendingEdit());
    Drag(Vec3d(4, 0, 4), Vec3d(7, 0, 4));
    EXPECT_FALSE(staged);
    ExpectPoint(2, Vec3d(7, 0, 4));
}

TEST_F(SplineDrawingTest, OneDeletedWhileItsPointIsHeldComesBackAsItWas)
{
    DrawCorner();
    DragHeld(Vec3d(4, 0, 4), Vec3d(7, 0, 4));
    (void)Workspace.DeleteSelection();
    Release(Vec3d(7, 0, 4));
    Commands.Undo();
    const EntityId back = Scene().GetAllEntities().back();
    const std::optional<SplineForm> form = SplineFormOf(Scene().GetRegistry().Components, back);
    ASSERT_TRUE(form.has_value());
    EXPECT_LE((Scene().TryGetWorldTransform(back)->TransformPoint(form->Knots[2].Position) - Vec3d(4, 0, 4)).Magnitude(), kNear);
}

TEST_F(SplineDrawingTest, ALockedOneIsNotEdited)
{
    DrawCorner();
    const EntityId spline = Selected();
    Scene().SetEntityLocked(spline, true);
    const SplineForm before = Drawn();
    ModifierFlags ctrl;
    ctrl.Ctrl = true;
    Drag(Vec3d(4, 0, 4), Vec3d(7, 0, 4));
    Click(Vec3d(4, 0, 0), ctrl);
    Key(SDLK_BACKSPACE);
    EXPECT_EQ(*SplineFormOf(Scene().GetRegistry().Components, spline), before);
}

TEST_F(SplineDrawingTest, OneWithASinglePointIsPickedByItsIcon)
{
    Click(Vec3d(2, 0, 2));
    const EntityId spline = Selected();
    Key(SDLK_RETURN);
    Take("select");
    Click(Vec3d(2, 0, 2));
    EXPECT_EQ(Selected(), spline);
}

TEST_F(SplineDrawingTest, OnAHandleNoNewPointIsShown)
{
    Click(Vec3d(0, 0, 0));
    Click(Vec3d(6, 0, 0));
    Move(Vec3d(3, 0, 0));
    EXPECT_FALSE(Workspace.Interaction.Overlay.PointHandles.empty());
    Move(Vec3d(2, 0, 0));
    EXPECT_TRUE(Workspace.Interaction.Overlay.PointHandles.empty()) << "a press takes the handle, a third of the way along";
}

TEST_F(SplineDrawingTest, AScaleThatFlattensItIsDrawn)
{
    DrawCorner();
    for (const Vec3d& scale : { Vec3d(0, 1, 1), Vec3d(1, 0, 1), Vec3d(1, 1, 0), Vec3d::Zero() })
    {
        Scene().SetTransform(Selected(), Transform3f(Vec3d::Zero(), Quatf::Identity(), scale));
        Scene().RefreshDerivedTransforms();
        ViewportAffordanceOutput output;
        Workspace.Affordances->Build(output);
        EXPECT_TRUE(std::ranges::all_of(output.Lines, [](const auto& line) {
            return std::isfinite(line.A.SqrMagnitude()) && std::isfinite(line.B.SqrMagnitude());
        }));
    }
}

TEST(PointSlide, GoesOverTheGridAtItsOwnHeightOrStraightOffIt)
{
    const GridPlane floor{ .Origin = Vec3d(0, 0.25f, 0), .Spacing = 1.0f };
    const Vec3d from(2, 3.25f, 2);
    const Vec3d eye(0, 10, 10);
    const auto toward = [&](const Vec3d& at) { return Ray3d(eye, (at - eye).Normalized()); };

    const std::optional<Vec3d> across = SlidePoint(from, toward(Vec3d(4.2f, 3.25f, 0.9f)), floor, PointSlide::AcrossGrid);
    ASSERT_TRUE(across);
    EXPECT_LE((*across - Vec3d(4, 3.25f, 1)).Magnitude(), kNear);
    const std::optional<Vec3d> off = SlidePoint(from, toward(Vec3d(2, 6.1f, 2)), floor, PointSlide::OffGrid);
    ASSERT_TRUE(off);
    EXPECT_LE((*off - Vec3d(2, 6.25f, 2)).Magnitude(), kNear);
    EXPECT_FALSE(SlidePoint(from, Ray3d(eye, Vec3d(0, 0, -1)), floor, PointSlide::AcrossGrid)) << "along the grid";
}
