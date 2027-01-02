#include "project/PlayTarget.h"
#include "project/Project.h"

#include "../support/TemporaryFolder.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Play tells the game where everything is, so it does not matter where the editor was started.
namespace
{
ProjectDescriptor ProjectIn(const TemporaryFolder& folder)
{
    folder.Write("build/game.so", "");
    folder.Write("assets/readme", "");
    folder.Write("base.spak", "");
    ProjectDescriptor project;
    project.Directory = folder.Folder.string();
    project.GameModulePath = project.Resolved("build/game.so");
    project.ContentRoots = { project.Resolved("base.spak"), project.Resolved("assets") };
    return project;
}
} // namespace

TEST(ProjectLaunchFlags, NameTheModuleAndEachRootInMountOrder)
{
    const TemporaryFolder folder;
    const ProjectDescriptor project = ProjectIn(folder);
    EXPECT_EQ(ProjectLaunchFlags(project),
              (std::vector<std::string>{ "--game", (folder.Folder / "build/game.so").string(),
                                         "--content-root", (folder.Folder / "base.spak").string(),
                                         "--content-root", (folder.Folder / "assets").string() }));
}

TEST(ProjectLaunchFlags, SayWhatTheGameIsOnlyWhenTheProjectStatesAnId)
{
    const TemporaryFolder folder;
    ProjectDescriptor project = ProjectIn(folder);
    const std::vector<std::string> bare = ProjectLaunchFlags(project);
    project.Name = "Tea House";
    EXPECT_EQ(ProjectLaunchFlags(project), bare) << "a game whose project has no id keeps the folder its own name gives";

    project.Id = "tea-house";
    project.Version = "1.2";
    std::vector<std::string> whole = bare;
    whole.insert(whole.end(), { "--app-id", "tea-house", "--app-name", "Tea House", "--app-version", "1.2" });
    EXPECT_EQ(ProjectLaunchFlags(project), whole);
}

TEST(MissingToPlay, NamesWhatIsNotThere)
{
    const TemporaryFolder folder;
    const ProjectDescriptor whole = ProjectIn(folder);
    EXPECT_EQ(MissingToPlay(whole), std::nullopt);

    ProjectDescriptor contentAlone = whole;
    contentAlone.GameModulePath.clear();
    EXPECT_TRUE(MissingToPlay(contentAlone).has_value());

    ProjectDescriptor unbuilt = whole;
    unbuilt.GameModulePath = whole.Resolved("build/other.so");
    EXPECT_NE(MissingToPlay(unbuilt).value_or("").find("other.so"), std::string::npos);

    ProjectDescriptor moved = whole;
    moved.ContentRoots.push_back(whole.Resolved("gone"));
    EXPECT_NE(MissingToPlay(moved).value_or("").find("gone"), std::string::npos);

    ProjectDescriptor notAFolder = whole;
    notAFolder.ContentRoots = { whole.GameModulePath };
    EXPECT_TRUE(MissingToPlay(notAFolder).has_value()) << "the game would refuse it too";
}
