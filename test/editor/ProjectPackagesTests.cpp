// A project over a game's packages: they are mounted under its own folder, and only the folder is authored.

#include "project/MaterialLibrary.h"
#include "project/Project.h"
#include "project/ProjectContentMount.h"
#include "../support/PackageFiles.h"

#include <assets/cook/ContentManifestCook.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace
{
struct ProjectPackages : testing::Test
{
    void SetUp() override { std::filesystem::create_directories(Folder / "assets"); }
    void TearDown() override
    {
        std::error_code ec;
        std::filesystem::remove_all(Folder, ec);
    }

    void Write(std::string_view relative, std::string_view text) const
    {
        const std::filesystem::path file = Folder / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::trunc) << text;
    }

    bool Load(std::string_view text)
    {
        Write("project.senchaproj", text);
        return ProjectDescriptor::Load((Folder / "project.senchaproj").string(), Project, &Error);
    }

    std::filesystem::path Folder =
        std::filesystem::temp_directory_path() / ("sencha_project_packages_" + std::to_string(std::random_device{}()));
    ProjectDescriptor Project;
    std::string Error;
};
}

TEST_F(ProjectPackages, OneThatDeclaresNoGroupsHasTheClientsApart)
{
    ASSERT_TRUE(Load(R"({ "name": "P", "contentRoots": ["assets"] })")) << Error;
    ASSERT_EQ(Project.PackageGroups.size(), 1u);
    EXPECT_EQ(Project.PackageGroups[0].Name, "client");
}

TEST_F(ProjectPackages, ItsGroupsAreReadAndSurviveASave)
{
    ASSERT_TRUE(Load(R"({ "name": "P", "contentRoots": ["assets"],
                          "packageGroups": [{ "name": "sound", "kinds": ["Audio"] }] })")) << Error;
    ASSERT_TRUE(Project.Save((Folder / "project.senchaproj").string(), &Error)) << Error;
    ProjectDescriptor saved;
    ASSERT_TRUE(ProjectDescriptor::Load((Folder / "project.senchaproj").string(), saved, &Error)) << Error;
    ASSERT_EQ(saved.PackageGroups.size(), 1u);
    EXPECT_EQ(saved.PackageGroups[0].Name, "sound");
    EXPECT_EQ(saved.PackageGroups[0].Kinds, std::vector{ AssetType::Audio });
}

TEST_F(ProjectPackages, OneWhoseGroupsMakeNoSenseIsRefusedWithWhy)
{
    EXPECT_FALSE(Load(R"({ "name": "P", "contentRoots": ["assets"],
                           "packageGroups": [{ "name": "a", "kinds": ["Picture"] }] })"));
    EXPECT_NE(Error.find("'Picture'"), std::string::npos) << Error;
}

TEST_F(ProjectPackages, ItsFolderIsMountedOverThePackagesNamedBeforeItAndIsTheOneToAuthorIn)
{
    Write("base/materials/wall.smat", R"({ "version": 2 })");
    Write("base/materials/floor.smat", R"({ "version": 2 })");
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(Folder / "base", logging.GetLogger<ProjectPackages>()));
    WritePackageFile(Folder / "game.spak", { .Runs = LaidOut(Folder / "base") });
    Write("assets/materials/wall.smat", R"({ "version": 2 })");
    ASSERT_TRUE(Load(R"({ "name": "Mod", "contentRoots": ["game.spak", "assets"] })")) << Error;

    EXPECT_EQ(Project.ContentFolders(), std::vector{ Folder / "assets" });
    EXPECT_EQ(Project.FirstContentFolder(), Folder / "assets");
    EXPECT_EQ(Project.ContentPackages(), std::vector{ Folder / "game.spak" });
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers);
    EXPECT_TRUE(MountProjectContent(Project, assets, logging));
    const AssetRecord* wall = assets.Registry.FindByPath("asset://materials/wall.smat");
    ASSERT_NE(wall, nullptr);
    EXPECT_EQ(LooseFileOf(*wall), Folder / "assets/materials/wall.smat");
    const AssetRecord* floor = assets.Registry.FindByPath("asset://materials/floor.smat");
    ASSERT_NE(floor, nullptr);
    EXPECT_TRUE(LooseFileOf(*floor).empty());

    MaterialLibrary pickable;
    pickable.Rescan(Project.ContentRoots);
    ASSERT_EQ(pickable.Materials().size(), 2u);
    EXPECT_EQ(pickable.Materials()[0].Path, "asset://materials/floor.smat");
    EXPECT_EQ(pickable.Materials()[1].Path, "asset://materials/wall.smat");
}
