// Mark Face for Link, then Link to Marked Face, through the workspace that
// clears the undo history on every focus change: the link changes no focus, so
// the history before it survives and the pair is one step on top of it.

#include "WorkspaceFixture.h"

#include "brush/BrushMesh.h"
#include "document/commands/PlaceEntityCommand.h"

#include <math/Angle.h>
#include <zone/WorldConnectionComponents.h>

namespace
{
std::size_t LinksIn(WorldDocument& world)
{
    std::size_t count = 0;
    const EditorScene& scene = world.LinkHostDocument().GetScene();
    for (const EntityId entity : scene.GetAllEntities())
        count += scene.GetRegistry().Components.HasComponent<WorldLink>(entity) ? 1 : 0;
    return count;
}
} // namespace

class WorkspaceLinkFacesTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        First = Workspace.World.FocusZone();
        Second = AddSecondZone();
        ASSERT_TRUE(Workspace.World.SetZoneBounds(First, Aabb3d({ -20, -5, -10 }, { -1, 10, 10 })));
        ASSERT_TRUE(Workspace.World.SetZoneBounds(Second, Aabb3d({ 1, -5, -10 }, { 20, 10, 10 })));
    }

    // A wall standing on the floor at `x`, thin along X, so its faces along X are upright.
    EntityId AddWall(float x) { return AddBrush({ x, 1.0, 0 }, { 0.25, 1.0, 0.5 }); }

    // Selects the face of the focused zone's `entity` whose normal points along `direction`.
    void SelectFaceLooking(EntityId entity, Vec3d direction)
    {
        const BrushMesh& mesh = *Scene().TryGetBrushMesh(entity);
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
        {
            if (BrushComputeFaceNormal(mesh, mesh.Faces[f]).Dot(direction) > 0.9f)
            {
                Select({ SelectableRef::FaceSelection(Registry(), entity, f) });
                return;
            }
        }
        ADD_FAILURE() << "no face looks that way";
    }

    ZoneId First;
    ZoneId Second;
};

TEST_F(WorkspaceLinkFacesTest, LinkToMarkedFaceKeepsTheHistoryBeforeIt)
{
    ASSERT_TRUE(Workspace.World.SetFocusZone(Second));
    SelectFaceLooking(AddWall(10), { -1, 0, 0 });
    ASSERT_TRUE(Workspace.Actions.CanMarkLinkFace());
    Workspace.Actions.MarkLinkFace();

    ASSERT_TRUE(Workspace.World.SetFocusZone(First));
    EditorDocument& here = Workspace.ActiveDocument();
    const EntityId wall = AddWall(-10);
    Commands.Execute(std::make_unique<PlaceEntityCommand>("", Transform3f::Identity(), here, Workspace.Selection));
    ASSERT_TRUE(Commands.CanUndo());

    SelectFaceLooking(wall, { 1, 0, 0 });
    ASSERT_TRUE(Workspace.Actions.CanLinkToMarkedFace());
    Workspace.Actions.LinkToMarkedFace();
    EXPECT_EQ(Workspace.World.FocusZone(), First);
    EXPECT_EQ(LinksIn(Workspace.World), 1u);
    EXPECT_FALSE(Workspace.Actions.CanLinkToMarkedFace()) << "the mark is used up";

    Commands.Undo();
    EXPECT_EQ(LinksIn(Workspace.World), 0u) << "the pair is one step";
    ASSERT_TRUE(Commands.CanUndo()) << "the history before the link survives it";
    const std::size_t before = here.GetScene().GetEntityCount();
    Commands.Undo();
    EXPECT_EQ(here.GetScene().GetEntityCount(), before - 1);
}

TEST_F(WorkspaceLinkFacesTest, AFaceDoesNotLinkToItself)
{
    const EntityId wall = AddWall(-10);
    SelectFaceLooking(wall, { 1, 0, 0 });
    Workspace.Actions.MarkLinkFace();

    Workspace.Actions.LinkToMarkedFace();
    EXPECT_EQ(LinksIn(Workspace.World), 0u);
    EXPECT_FALSE(Commands.CanUndo());
}

// Each opening's top points away from where the designer stood at that face's own
// click, which may be a camera move apart.
TEST_F(WorkspaceLinkFacesTest, TheTopOfAnOpeningInAFloorIsAwayFromTheView)
{
    const EntityId floor = AddBrush({ -10, -0.25, 0 }, { 2.0, 0.25, 2.0 });
    const EntityId ceiling = AddBrush({ -10, 4.25, 0 }, { 2.0, 0.25, 2.0 });
    const auto lookAlong = [&](float yawDegrees, float pitchDegrees) {
        Workspace.Layout.ActivateFacing(ViewportOrientation::Perspective);
        Workspace.Layout.Active()->Camera.Yaw = ToRadians(yawDegrees);
        Workspace.Layout.Active()->Camera.Pitch = ToRadians(pitchDegrees);
    };
    const auto topOf = [&](bool endB) {
        const EditorScene& links = Workspace.World.LinkHostDocument().GetScene();
        for (const EntityId entity : links.GetAllEntities())
            if (const WorldLink* link = links.GetRegistry().Components.TryGet<WorldLink>(entity))
                return Scene().TryGetWorldTransform(
                    Scene().EntityWithPersistentId((endB ? link->EndpointB : link->EndpointA).Target))->Up();
        ADD_FAILURE() << "no link";
        return Vec3d{};
    };

    SelectFaceLooking(floor, { 0, 1, 0 });
    lookAlong(-80.0f, -70.0f);
    Workspace.Actions.MarkLinkFace();
    SelectFaceLooking(ceiling, { 0, -1, 0 });
    lookAlong(10.0f, 60.0f);
    Workspace.Actions.LinkToMarkedFace();
    EXPECT_NEAR(topOf(false).X, 1.0f, 1.0e-4f) << "the floor was marked looking down and east";
    EXPECT_NEAR(topOf(true).Z, -1.0f, 1.0e-4f) << "the ceiling was linked looking up and north";
    Commands.Undo();

    SelectFaceLooking(floor, { 0, 1, 0 });
    Workspace.Layout.ActivateFacing(ViewportOrientation::Top);
    Workspace.Actions.MarkLinkFace();
    SelectFaceLooking(AddWall(-15), { 1, 0, 0 });
    Workspace.Actions.LinkToMarkedFace();
    const Vec3d screenUp = Workspace.Layout.Active()->Camera.GetOrthoUpVector();
    EXPECT_NEAR(topOf(false).Dot(screenUp), 1.0f, 1.0e-4f) << "from straight above, towards the top of the screen";
}

// A level without a world holds its own links, so its faces link as a world's do.
TEST_F(WorkspaceLinkFacesTest, FacesOfALevelWithoutAWorldLinkInTheLevel)
{
    Workspace.World.New();
    ASSERT_FALSE(Workspace.World.IsWorld());
    const EntityId near = AddWall(-10);
    const EntityId far = AddWall(10);
    SelectFaceLooking(near, { 1, 0, 0 });
    ASSERT_TRUE(Workspace.Actions.CanMarkLinkFace());
    Workspace.Actions.MarkLinkFace();
    SelectFaceLooking(far, { -1, 0, 0 });
    ASSERT_TRUE(Workspace.Actions.CanLinkToMarkedFace());
    const std::size_t before = Scene().GetEntityCount();
    Workspace.Actions.LinkToMarkedFace();
    EXPECT_EQ(LinksIn(Workspace.World), 1u);
    EXPECT_EQ(Scene().GetEntityCount(), before + 3) << "the link and both apertures, all in the level";
    Workspace.World.Revalidate();
    EXPECT_TRUE(Workspace.World.ValidationRecords().empty());
    Commands.Undo();
    EXPECT_EQ(Scene().GetEntityCount(), before) << "one step";
}
