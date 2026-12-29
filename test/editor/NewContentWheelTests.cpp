#include "shell/NewContentWheel.h"
#include "workspaces/IWorkspace.h"
#include "workspaces/WorkspaceHost.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace
{
class MakingWorkspace final : public IWorkspace
{
public:
    explicit MakingWorkspace(std::vector<std::string>& madeFrom) : MadeFrom(madeFrom) {}
    void SetVisible(bool) override {}
    bool CreateFrom(const ProjectFile& file) override
    {
        MadeFrom.push_back(file.AssetPath);
        return true;
    }

private:
    std::vector<std::string>& MadeFrom;
};

struct NewContentWheelTest : ::testing::Test
{
    static ProjectFile Scene(const std::string& name, bool abstract)
    {
        return { .AssetPath = "asset://" + name + ".sscene", .FilePath = name + ".sscene", .Extension = ".sscene",
                 .Abstract = abstract };
    }

    std::vector<std::string> MadeFrom;
    std::vector<ProjectFile> Project;
    int Chosen = 0;
    WorkspaceHost Host{ { WorkspaceKind{ .Id = "level",
                                         .DisplayName = "Level",
                                         .Create = [this] { return std::make_unique<MakingWorkspace>(MadeFrom); },
                                         .Creates = { { .Id = "file.new", .Label = "New Level", .Category = "File" } },
                                         .CreatesFrom = { { "New Prefab From", { ".sscene" } } } } },
                        true,
                        PresentationId{ 1, 1 } };
    NewContentWheel Wheel{ Host, Project, [this] { ++Chosen; } };
};
} // namespace

TEST_F(NewContentWheelTest, EachPrefabThereIsOnlyToBeBuiltOnIsOffered)
{
    Project = { Scene("enemy_blank", true), Scene("guard", false), Scene("door_blank", true) };
    Project.push_back({ .AssetPath = "asset://brain.sdata", .Extension = ".sdata", .Abstract = true });
    Wheel.Opening({});
    ASSERT_EQ(Wheel.Count(), 2);
    EXPECT_EQ(Wheel.Item(1).Label, "New Prefab From");
    ASSERT_EQ(Wheel.Variants(1).size(), 2u);
    EXPECT_EQ(Wheel.Variants(1)[0].Label, "enemy_blank");
    EXPECT_EQ(Wheel.Variants(1)[1].Label, "door_blank");

    Wheel.Select(1, -1);
    EXPECT_EQ(Chosen, 0) << "it has to say from which";
    Wheel.Select(1, 1);
    EXPECT_EQ(Chosen, 1);
    Host.ApplyRequests();
    EXPECT_EQ(MadeFrom, std::vector<std::string>{ "asset://door_blank.sscene" });
}

TEST_F(NewContentWheelTest, WithNothingToBuildOnOnlyTheActionsAreOffered)
{
    Project = { Scene("guard", false) };
    Wheel.Opening({});
    EXPECT_EQ(Wheel.Count(), 1);
    EXPECT_TRUE(Wheel.Variants(0).empty());
}
