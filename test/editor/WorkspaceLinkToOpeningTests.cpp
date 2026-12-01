// Link To Opening, through the workspace that clears the undo history on
// every focus change: the pick changes no focus, so the history before it
// survives and the pair is one step on top of it.

#include "WorkspaceFixture.h"

#include "authoring/EditorComponentAdapter.h"
#include "document/SpaceComponents.h"
#include "document/commands/PlaceEntityCommand.h"

#include <zone/WorldConnectionComponents.h>

namespace
{
std::size_t LinksIn(WorldDocument& world)
{
    std::size_t count = 0;
    const EditorScene& scene = world.WorldSceneDocument().GetScene();
    for (const EntityId entity : scene.GetAllEntities())
        count += scene.GetRegistry().Components.HasComponent<WorldLink>(entity) ? 1 : 0;
    return count;
}

EntityId AddOpening(EditorDocument& document, Vec3d sill)
{
    EditorScene& scene = document.GetScene();
    const EntityId entity = scene.CreateEntity(sill);
    scene.GetRegistry().Components.AddComponent(entity, Opening{ .Width = 1.0f, .Height = 2.0f });
    scene.RefreshDerivedTransforms();
    return entity;
}
} // namespace

TEST_F(WorkspaceTest, LinkToOpeningKeepsTheHistoryBeforeIt)
{
    WorldDocument& world = Workspace.World;
    const ZoneId first = world.FocusZone();
    const ZoneId second = AddSecondZone();
    ASSERT_TRUE(world.SetZoneBounds(first, Aabb3d({ -20, -5, -10 }, { -1, 10, 10 })));
    ASSERT_TRUE(world.SetZoneBounds(second, Aabb3d({ 1, -5, -10 }, { 20, 10, 10 })));
    EditorDocument& here = Workspace.ActiveDocument();
    const EntityId door = AddOpening(here, { -10, 0, 0 });
    const EntityId arch = AddOpening(*world.ZoneDocument(second), { 10, 0, 0 });
    Commands.Execute(std::make_unique<PlaceEntityCommand>("", Transform3f::Identity(), here, Workspace.Selection));
    ASSERT_TRUE(Commands.CanUndo());

    const IEditorComponentAdapter* adapter = Workspace.Affordances->Registry().Find(ResolveComponentTypeId<Opening>());
    ASSERT_NE(adapter, nullptr);
    EditorComponentInspectorContext context{ .World = world,
                                             .Document = here,
                                             .Scene = here.GetScene(),
                                             .Selection = Workspace.Selection,
                                             .Commands = Commands,
                                             .Entity = door };
    const std::string target = PersistentEntityIdToString(world.ZoneDocument(second)->GetScene().PersistentIdOf(arch));
    ASSERT_EQ(adapter->SetInspectorValue(context, "link_to", target), PropertyEditResult::Applied);
    EXPECT_EQ(world.FocusZone(), first);
    EXPECT_EQ(LinksIn(world), 1u);

    Commands.Undo();
    EXPECT_EQ(LinksIn(world), 0u) << "the pair is one step";
    ASSERT_TRUE(Commands.CanUndo()) << "the history before the pick survives it";
    const std::size_t before = here.GetScene().GetEntityCount();
    Commands.Undo();
    EXPECT_EQ(here.GetScene().GetEntityCount(), before - 1);
}
