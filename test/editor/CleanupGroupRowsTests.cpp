#include "WorkspaceFixture.h"

#include "authoring/CleanupGroupProperties.h"
#include "document/BrushComponents.h"
#include "workspace/SceneSettingsSource.h"

#include <gtest/gtest.h>

// A level's cleanup groups are edited in its scene settings: added, renamed,
// set to trim against Main or not, and removed while no brush names them. Each
// edit is one undoable step.
namespace
{
class CleanupGroupRowsTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Workspace.World.New();
    }

    PropertyEditResult Commit(std::string_view key, std::string_view value)
    {
        return Settings.BeginEdit(key) ? Settings.CommitEdit(key, value) : PropertyEditResult::Refused;
    }

    [[nodiscard]] const CleanupGroups& Groups() { return Workspace.World.FocusDocument().GetCleanupGroups(); }

    SceneSettingsSource Settings{ Workspace };
};
} // namespace

TEST_F(CleanupGroupRowsTest, AGroupIsAddedRenamedAndSetEachAsOneStep)
{
    ASSERT_EQ(Settings.Act("cleanup_groups", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Groups().Groups.size(), 1u);
    const std::string key = "cleanup_groups.g" + std::to_string(Groups().Groups.front().Id.Value);
    EXPECT_TRUE(Groups().Groups.front().TrimsAgainstMain);

    EXPECT_EQ(Commit(key + ".name", "Rubble"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit(key + ".trims", "false"), PropertyEditResult::Applied);
    EXPECT_EQ(Groups().Groups.front().Name, "Rubble");
    EXPECT_FALSE(Groups().Groups.front().TrimsAgainstMain);

    Commands.Undo();
    EXPECT_TRUE(Groups().Groups.front().TrimsAgainstMain);
    Commands.Undo();
    EXPECT_NE(Groups().Groups.front().Name, "Rubble");
    Commands.Undo();
    EXPECT_TRUE(Groups().Groups.empty());
}

TEST_F(CleanupGroupRowsTest, ANameTakenOrOfferedByTheChoiceIsRefused)
{
    ASSERT_EQ(Settings.Act("cleanup_groups", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Settings.Act("cleanup_groups", "add", {}), PropertyEditResult::Applied);
    const std::string first = "cleanup_groups.g" + std::to_string(Groups().Groups[0].Id.Value) + ".name";
    const std::string second = "cleanup_groups.g" + std::to_string(Groups().Groups[1].Id.Value) + ".name";
    ASSERT_EQ(Commit(first, "Rubble"), PropertyEditResult::Applied);
    for (const std::string_view name : { "Rubble", "Detail", "None", "Main", "" })
        EXPECT_NE(Commit(second, name), PropertyEditResult::Applied) << name;
}

TEST_F(CleanupGroupRowsTest, AGroupABrushNamesCannotBeRemoved)
{
    ASSERT_EQ(Settings.Act("cleanup_groups", "add", {}), PropertyEditResult::Applied);
    const CleanupGroupId id = Groups().Groups.front().Id;
    const std::string key = "cleanup_groups.g" + std::to_string(id.Value);
    EditorScene& scene = Workspace.World.FocusDocument().GetScene();
    BrushCookSettings settings;
    settings.Cleanup = BrushCleanup::Group;
    settings.Group = id;
    const EntityId brush = scene.CreateBrush({ 0, 0, 0 });
    scene.GetRegistry().Components.AddComponent(brush, settings);

    EXPECT_NE(Settings.Act(key, "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Groups().Groups.size(), 1u);

    scene.GetRegistry().Components.RemoveComponent<BrushCookSettings>(brush);
    EXPECT_EQ(Settings.Act(key, "remove", {}), PropertyEditResult::Applied);
    EXPECT_TRUE(Groups().Groups.empty());
    Commands.Undo();
    EXPECT_EQ(Groups().Groups.size(), 1u);
}
