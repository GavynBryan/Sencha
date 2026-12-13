// Mark Face for Link, then Link to Marked Face, through the workspace that
// clears the undo history on every focus change: the link changes no focus, so
// the history before it survives and the pair is one step on top of it.

#include "WorkspaceFixture.h"

#include "brush/BrushMesh.h"
#include "document/commands/PlaceEntityCommand.h"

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

TEST_F(WorkspaceLinkFacesTest, AFaceDoesNotLinkToItselfOrToALeaningFace)
{
    const EntityId wall = AddWall(-10);
    SelectFaceLooking(wall, { 1, 0, 0 });
    Workspace.Actions.MarkLinkFace();

    Workspace.Actions.LinkToMarkedFace();
    EXPECT_EQ(LinksIn(Workspace.World), 0u) << "the same face at both ends";

    SelectFaceLooking(wall, { 0, 1, 0 });
    Workspace.Actions.LinkToMarkedFace();
    EXPECT_EQ(LinksIn(Workspace.World), 0u) << "a floor or ceiling face carries no link end";
    EXPECT_FALSE(Commands.CanUndo());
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
