#include "project/ProjectFiles.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <span>

// A project's content as the editor finds it: every content file under its
// roots, named by asset path, a data asset knowing its subtype, and none of
// the cooked output or the project's own bookkeeping.
namespace
{
class ContentRoot
{
public:
    ContentRoot()
    {
        std::random_device seed;
        Root = std::filesystem::temp_directory_path() / ("sencha_project_files_" + std::to_string(seed()));
        Write("materials/dev/glass.smat", "{}");
        Write("data/run.sdata", R"({ "type": "movement.profile", "version": 1, "data": {} })");
        Write("textures/Checker.PNG", "png");
        Write("textures/Checker.PNG.meta", "{}");
        Write("levels/hub.sworld.user.json", "{}");
        Write(".cooked/glass.smat", "{}");
        Write("levels/.trash/old.sscene", "{}");
    }
    ~ContentRoot()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    std::filesystem::path Root;

    void Write(const char* relative, const char* text) const
    {
        std::filesystem::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative) << text;
    }
};
} // namespace

TEST(ProjectFiles, EveryContentFileIsFoundAndNothingElse)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { content.Root };
    const std::vector<ProjectFile> files = ScanProjectFiles(roots);
    std::vector<std::string> paths;
    for (const ProjectFile& file : files)
        paths.push_back(file.AssetPath);
    EXPECT_EQ(paths, (std::vector<std::string>{ "asset://data/run.sdata", "asset://materials/dev/glass.smat",
                                                "asset://textures/Checker.PNG" }));
    EXPECT_EQ(files[0].Subtype, "movement.profile");
    EXPECT_TRUE(files[1].Subtype.empty());
    EXPECT_EQ(files[2].Extension, ".png") << "the kind is read in lower case";
    EXPECT_GT(files[0].Size, 0u);
}

TEST(ProjectFiles, WhatIsOnlyEverExtendedOrIncludedSaysSo)
{
    ContentRoot content;
    content.Write("prefabs/body.sscene", "{ format_version: 3, abstract: true, entities: [] }");
    content.Write("prefabs/guard.sscene", "{ format_version: 3, entities: [] }");
    const std::filesystem::path roots[] = { content.Root };
    EXPECT_TRUE(FindProjectFile(roots, "asset://prefabs/body.sscene")->Abstract);
    EXPECT_FALSE(FindProjectFile(roots, "asset://prefabs/guard.sscene")->Abstract);
}

TEST(ProjectFiles, OneFileIsFoundByItsAssetPath)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { std::filesystem::temp_directory_path() / "nowhere", content.Root };
    const std::optional<ProjectFile> found = FindProjectFile(roots, "asset://data/run.sdata");
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->Subtype, "movement.profile");
    EXPECT_EQ(found->FilePath, content.Root / "data/run.sdata");
    EXPECT_FALSE(FindProjectFile(roots, "asset://data/missing.sdata").has_value());
    EXPECT_FALSE(FindProjectFile(roots, "data/run.sdata").has_value()) << "an asset path, not a file path";
}

// A file outside the registry is found by the id it states once its hint goes
// stale; a hint that still holds keeps its path and gains the id.
TEST(ProjectFiles, AReferenceIsMadeCurrentFromTheProjectsFiles)
{
    ContentRoot content;
    content.Write("prefabs/moved/door.sscene", R"({ id: "00000000000000d0", format_version: 3 })");
    const std::vector<std::filesystem::path> roots{ content.Root };

    const AssetRef stale = CurrentInProject(roots, AssetRef{ AssetType::Scene, "asset://prefabs/door.sscene", AssetId{ 0xd0 } });
    EXPECT_EQ(stale.Path, "asset://prefabs/moved/door.sscene");

    const AssetRef bare = CurrentInProject(roots, AssetRef{ AssetType::Material, "asset://materials/dev/glass.smat" });
    EXPECT_EQ(bare.Id, AssetIdOfPath("asset://materials/dev/glass.smat")) << "it states none, so it has its path's";

    const AssetRef gone = CurrentInProject(roots, AssetRef{ AssetType::Scene, "asset://prefabs/gone.sscene", AssetId{ 0xee } });
    EXPECT_EQ(gone.Path, "asset://prefabs/gone.sscene");
    EXPECT_EQ(gone.Id, AssetId{ 0xee });
}

TEST(ProjectFiles, ASubtypeScanFindsTheDataAssetsOfThatSubtypeAlone)
{
    ContentRoot content;
    content.Write("data/walk.sdata", R"({ "type": "movement.profile", "version": 1, "data": {} })");
    content.Write("data/nav.sdata", R"({ "type": "navigation.settings", "version": 1, "data": {} })");
    content.Write("levels/movement.profile.sscene", R"({ "type": "movement.profile" })");
    const std::filesystem::path roots[] = { content.Root };
    std::vector<std::string> paths;
    for (const ProjectFile& file : ScanProjectFilesOfSubtype(roots, "movement.profile"))
        paths.push_back(file.AssetPath);
    EXPECT_EQ(paths, (std::vector<std::string>{ "asset://data/run.sdata", "asset://data/walk.sdata" }))
        << "only data assets are asked their subtype";
    EXPECT_TRUE(ScanProjectFilesOfSubtype(roots, "level.conventions").empty());
}

namespace
{
std::vector<std::string> DescribedAs(std::span<const ProjectFile> files)
{
    std::vector<std::string> described;
    for (const ProjectFile& file : files)
        described.push_back(file.AssetPath + " " + file.Subtype + " "
                            + (file.StatedId ? AssetIdToString(*file.StatedId) : std::string("-")) + " "
                            + std::to_string(file.Size));
    return described;
}

// Puts back a file's modified time, so only its contents say it changed.
void KeepModifiedTime(const std::filesystem::path& file, std::filesystem::file_time_type modified)
{
    std::filesystem::last_write_time(file, modified);
}
} // namespace

TEST(ProjectFileIndex, AFirstRefreshFindsWhatAScanFinds)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { content.Root };
    ProjectFileIndex index;
    EXPECT_TRUE(index.Refresh(roots));
    EXPECT_EQ(DescribedAs(index.Files()), DescribedAs(ScanProjectFiles(roots)));
}

TEST(ProjectFileIndex, AnUnchangedProjectIsNotReadAgain)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { content.Root };
    ProjectFileIndex index;
    ASSERT_TRUE(index.Refresh(roots));
    EXPECT_FALSE(index.Refresh(roots));

    // Same size, same time, other contents: only a read would see the new subtype.
    const std::filesystem::path run = content.Root / "data/run.sdata";
    const std::filesystem::file_time_type modified = std::filesystem::last_write_time(run);
    content.Write("data/run.sdata", R"({ "type": "movement.profilf", "version": 1, "data": {} })");
    KeepModifiedTime(run, modified);
    EXPECT_FALSE(index.Refresh(roots));
    EXPECT_EQ(index.Files()[0].Subtype, "movement.profile") << "the file was not read again";
}

TEST(ProjectFileIndex, AChangedAddedOrRemovedFileIsSeen)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { content.Root };
    ProjectFileIndex index;
    ASSERT_TRUE(index.Refresh(roots));

    content.Write("data/run.sdata", R"({ "type": "navigation.settings", "version": 1, "data": {} })");
    content.Write("data/new.sdata", R"({ "type": "movement.profile", "version": 1, "data": {} })");
    std::filesystem::remove(content.Root / "materials/dev/glass.smat");
    EXPECT_TRUE(index.Refresh(roots));
    EXPECT_EQ(DescribedAs(index.Files()), DescribedAs(ScanProjectFiles(roots)));
    ASSERT_EQ(index.Files().size(), 3u);
    EXPECT_EQ(index.Files()[1].Subtype, "navigation.settings");

    std::filesystem::remove(content.Root / "data/new.sdata");
    EXPECT_TRUE(index.Refresh(roots)) << "a removal alone is a change";
    EXPECT_EQ(index.Files().size(), 2u);
}

// A texture states its id in its sidecar, so a new sidecar changes the texture
// even though the texture's own file did not move.
TEST(ProjectFileIndex, AFileIsReadAgainWhenTheSidecarStatingItsIdChanges)
{
    ContentRoot content;
    const std::filesystem::path roots[] = { content.Root };
    ProjectFileIndex index;
    ASSERT_TRUE(index.Refresh(roots));
    ASSERT_FALSE(index.Files()[2].StatedId.has_value());

    const AssetId id = AssetIdOfPath("asset://textures/elsewhere.png");
    content.Write("textures/Checker.PNG.meta", ("{ \"id\": \"" + AssetIdToString(id) + "\" }").c_str());
    EXPECT_TRUE(index.Refresh(roots));
    EXPECT_EQ(index.Files()[2].StatedId, id);
}

// A file under two roots is one file: the second sighting is not a change.
TEST(ProjectFileIndex, AFileUnderTwoRootsDoesNotReadAsChangedEveryTime)
{
    ContentRoot content;
    const std::filesystem::path twice[] = { content.Root, content.Root };
    const std::filesystem::path nested[] = { content.Root, content.Root / "data" };
    for (const std::span<const std::filesystem::path> roots : { std::span(twice), std::span(nested) })
    {
        ProjectFileIndex index;
        ASSERT_TRUE(index.Refresh(roots));
        EXPECT_FALSE(index.Refresh(roots));
        EXPECT_FALSE(index.Refresh(roots));
    }
}
