#include "ScopedEnv.h"
#include "project/Project.h"
#include "project/ProjectArgs.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace
{
    class ProjectArgsTest : public ::testing::Test
    {
    protected:
        static std::optional<std::string> Resolve(std::vector<const char*> args)
        {
            args.insert(args.begin(), "editor");
            int count = static_cast<int>(args.size());
            args.push_back(nullptr);
            return TakeProjectPath(count, const_cast<char**>(args.data()));
        }

        // The invoking shell may name a project of its own.
        ScopedEnv NoProject{ "SENCHA_PROJECT", nullptr };
    };
}

TEST_F(ProjectArgsTest, NoSourcesYieldsEmpty)
{
    EXPECT_FALSE(Resolve({}).has_value());
}

TEST_F(ProjectArgsTest, ProjectFlagResolves)
{
    const auto path = Resolve({"--project", "/tmp/demo/project.senchaproj"});
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(*path, "/tmp/demo/project.senchaproj");
}

TEST_F(ProjectArgsTest, FlagWithoutValueIsIgnored)
{
    EXPECT_FALSE(Resolve({"--project"}).has_value());
}

TEST_F(ProjectArgsTest, EnvironmentIsFallback)
{
    const ScopedEnv project("SENCHA_PROJECT", "/tmp/env/project.senchaproj");
    const auto path = Resolve({});
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(*path, "/tmp/env/project.senchaproj");
}

TEST_F(ProjectArgsTest, FlagWinsOverEnvironment)
{
    const ScopedEnv project("SENCHA_PROJECT", "/tmp/env/project.senchaproj");
    const auto path = Resolve({"--project", "/tmp/flag/project.senchaproj"});
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(*path, "/tmp/flag/project.senchaproj");
}

TEST_F(ProjectArgsTest, FlagCoexistsWithConsoleCommands)
{
    const auto path = Resolve({"+map", "levels/demo", "--project", "/tmp/p.senchaproj"});
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(*path, "/tmp/p.senchaproj");
}

namespace
{
    std::filesystem::path MakeTempProjectDir(const char* name)
    {
        const auto dir = std::filesystem::temp_directory_path() / "sencha_project_tests" / name;
        std::filesystem::remove_all(dir);
        return dir;
    }
}

TEST(ProjectDescriptorTest, CreateThenLoadRoundTrips)
{
    const auto dir = MakeTempProjectDir("roundtrip");

    ProjectDescriptor created;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::Create(dir.string(), "Demo", created, &error)) << error;

    ProjectDescriptor loaded;
    const auto descriptorPath = dir / "project.senchaproj";
    ASSERT_TRUE(ProjectDescriptor::Load(descriptorPath.string(), loaded, &error)) << error;

    EXPECT_EQ(loaded.Name, "Demo");
    EXPECT_EQ(loaded.GameModulePath, created.GameModulePath);
    EXPECT_EQ(loaded.ContentRoots, created.ContentRoots);
    ASSERT_EQ(loaded.ContentRoots.size(), 1u);
    EXPECT_TRUE(std::filesystem::exists(loaded.ContentRoots[0]));

    std::filesystem::remove_all(dir);
}

TEST(ProjectDescriptorTest, OneCreatedAtARelativePathKnowsWhereItIs)
{
    const auto dir = MakeTempProjectDir("relative");
    std::filesystem::create_directories(dir);
    const std::filesystem::path before = std::filesystem::current_path();
    std::filesystem::current_path(dir);
    ProjectDescriptor created;
    std::string error;
    const bool made = ProjectDescriptor::Create("game", "", created, &error);
    const std::filesystem::path game = std::filesystem::current_path() / "game";
    std::filesystem::current_path(before);

    ASSERT_TRUE(made) << error;
    EXPECT_EQ(created.Name, "game");
    EXPECT_EQ(created.GameModulePath, (game / "build/game.so").string());
    EXPECT_EQ(created.ContentRoots, std::vector<std::string>{ (game / "assets").string() });
    std::filesystem::remove_all(dir);
}

TEST(ProjectDescriptorTest, ProjectFolderIsRelocatable)
{
    const auto original = MakeTempProjectDir("relocate_a");
    const auto moved = MakeTempProjectDir("relocate_b");

    ProjectDescriptor created;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::Create(original.string(), "Roaming", created, &error)) << error;

    std::filesystem::rename(original, moved);

    ProjectDescriptor loaded;
    const auto descriptorPath = moved / "project.senchaproj";
    ASSERT_TRUE(ProjectDescriptor::Load(descriptorPath.string(), loaded, &error)) << error;

    // Relative paths in the file resolve against the file's new directory.
    ASSERT_EQ(loaded.ContentRoots.size(), 1u);
    EXPECT_EQ(loaded.ContentRoots[0],
              (moved / "assets").lexically_normal().string());

    std::filesystem::remove_all(moved);
}

TEST(ProjectDescriptorTest, AnEmptyGameModuleNamesNoModule)
{
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "sencha_project_no_module";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "project.senchaproj";
    std::ofstream(file) << R"({ "name": "Content only", "gameModule": "", "contentRoots": ["assets"] })";

    ProjectDescriptor loaded;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::Load(file.string(), loaded, &error)) << error;
    EXPECT_TRUE(loaded.GameModulePath.empty()) << "an empty module resolved to " << loaded.GameModulePath;
    ASSERT_TRUE(loaded.Save(file.string(), &error)) << error;
    ProjectDescriptor reloaded;
    ASSERT_TRUE(ProjectDescriptor::Load(file.string(), reloaded, &error)) << error;
    EXPECT_TRUE(reloaded.GameModulePath.empty());
    std::filesystem::remove_all(dir);
}
