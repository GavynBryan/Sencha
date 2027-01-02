#include <gtest/gtest.h>

#include "project/Project.h"

#include <filesystem>
#include <fstream>
#include <string>

//=============================================================================
// A new project as a copy of a starter template: what comes across, what stays
// behind, and what the descriptor says afterwards.
//=============================================================================
namespace
{
    void Write(const std::filesystem::path& path, std::string_view text)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path);
        out << text;
    }

    class TemplateRoot
    {
    public:
        TemplateRoot()
            : Root(std::filesystem::temp_directory_path()
                   / (std::string("sencha-project-template-") + testing::UnitTest::GetInstance()->current_test_info()->name()))
        {
            std::filesystem::remove_all(Root);
            Template = Root / "template";
            Write(Template / "project.senchaproj",
                  R"({"id":"some-template","name":"Some Template","version":"0.1.0","icon":"art/game.ico","gameModule":"build/game.so","contentRoots":["assets"]})");
            Write(Template / "CMakeLists.txt", "# a front door\n");
            Write(Template / "src" / "Game.cpp", "// game\n");
            Write(Template / "assets" / "levels" / "room.sscene", "{}");
            Write(Template / ".gitignore", "/build/\n");
            // Local state a working copy carries and a new project must not.
            Write(Template / "build" / "game.so", "binary");
            Write(Template / "assets" / ".cooked" / "levels" / "room.smap", "cooked");
            Write(Template / "assets" / "levels" / "room.sworld.user.json", "{}");
        }

        ~TemplateRoot()
        {
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }

        std::filesystem::path Root;
        std::filesystem::path Template;
    };
}

TEST(ProjectTemplate, CopiesSourcesAndContentAndRenames)
{
    const TemplateRoot fixture;
    const std::filesystem::path target = fixture.Root / "my-game";

    ProjectDescriptor descriptor;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::CreateFromTemplate(
        fixture.Template.string(), target.string(), "My Game", descriptor, &error))
        << error;

    EXPECT_TRUE(std::filesystem::exists(target / "CMakeLists.txt"));
    EXPECT_TRUE(std::filesystem::exists(target / "src" / "Game.cpp"));
    EXPECT_TRUE(std::filesystem::exists(target / "assets" / "levels" / "room.sscene"));
    EXPECT_TRUE(std::filesystem::exists(target / ".gitignore"))
        << "the ignore list is what keeps the copy's own local state out of its repository";
    EXPECT_EQ(descriptor.Name, "My Game");

    ProjectDescriptor reloaded;
    ASSERT_TRUE(ProjectDescriptor::Load((target / "project.senchaproj").string(), reloaded, &error))
        << error;
    EXPECT_EQ(reloaded.Name, "My Game");
    EXPECT_EQ(reloaded.Id, "my-game") << "or its players' saves would be in the template's folder";
    EXPECT_EQ(reloaded.Version, "0.1.0");
    EXPECT_EQ(std::filesystem::path(reloaded.Icon), target / "art" / "game.ico");
    EXPECT_EQ(std::filesystem::path(reloaded.GameModulePath).lexically_normal(),
              (target / "build" / "game.so").lexically_normal())
        << "the module path is the copy's, not the template's";
}

TEST(ProjectTemplate, ANameWithNoLatinLetterTakesItsIdFromTheFolderAndNeverTheTemplates)
{
    const TemplateRoot fixture;
    const std::string name = "\xE8\x8C\xB6\xE5\xAE\xA4";
    ProjectDescriptor descriptor;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::CreateFromTemplate(fixture.Template.string(), (fixture.Root / "Tea House").string(),
                                                      name, descriptor, &error)) << error;
    EXPECT_EQ(descriptor.Name, name);
    EXPECT_EQ(descriptor.Id, "tea-house");

    const std::filesystem::path unnameable = fixture.Root / name;
    EXPECT_FALSE(ProjectDescriptor::CreateFromTemplate(fixture.Template.string(), unnameable.string(), {}, descriptor, &error));
    EXPECT_NE(error.find(name), std::string::npos) << error;
    EXPECT_FALSE(ProjectDescriptor::Create(unnameable.string(), {}, descriptor, &error));
    EXPECT_FALSE(std::filesystem::exists(unnameable)) << "a refused project leaves nothing behind";
}

TEST(ProjectDescriptor, AProjectWithNoIdIsGivenNone)
{
    const TemplateRoot fixture;
    const std::string file = (fixture.Root / "old" / "project.senchaproj").string();
    Write(file, R"({"name":"Old Game","gameModule":"build/game.so"})");
    ProjectDescriptor descriptor;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::Load(file, descriptor, &error)) << error;
    ASSERT_TRUE(descriptor.Save(file, &error)) << error;
    ASSERT_TRUE(ProjectDescriptor::Load(file, descriptor, &error)) << error;
    EXPECT_TRUE(descriptor.Id.empty()) << "an id it did not choose would move its saves";
    EXPECT_EQ(descriptor.AsRead.Find("id"), nullptr);
}

TEST(ProjectDescriptor, AnIdThatIsNoFolderNameIsRefused)
{
    const TemplateRoot fixture;
    const std::string file = (fixture.Root / "odd" / "project.senchaproj").string();
    Write(file, R"({"id":"Odd Game","name":"Odd Game","gameModule":""})");
    ProjectDescriptor descriptor;
    std::string error;
    EXPECT_FALSE(ProjectDescriptor::Load(file, descriptor, &error));
    EXPECT_NE(error.find("Odd Game"), std::string::npos) << error;
}

TEST(ProjectTemplate, LeavesLocalStateBehind)
{
    const TemplateRoot fixture;
    const std::filesystem::path target = fixture.Root / "clean";

    ProjectDescriptor descriptor;
    std::string error;
    ASSERT_TRUE(ProjectDescriptor::CreateFromTemplate(
        fixture.Template.string(), target.string(), "", descriptor, &error)) << error;

    EXPECT_FALSE(std::filesystem::exists(target / "build"));
    EXPECT_FALSE(std::filesystem::exists(target / "assets" / ".cooked"));
    EXPECT_FALSE(std::filesystem::exists(target / "assets" / "levels" / "room.sworld.user.json"));
    EXPECT_EQ(descriptor.Name, "clean") << "no name given: the directory names the project";
}

TEST(ProjectTemplate, RefusesToOverwriteAnExistingProject)
{
    const TemplateRoot fixture;
    const std::filesystem::path target = fixture.Root / "taken";
    Write(target / "project.senchaproj", "{}");

    ProjectDescriptor descriptor;
    std::string error;
    EXPECT_FALSE(ProjectDescriptor::CreateFromTemplate(
        fixture.Template.string(), target.string(), "", descriptor, &error));
    EXPECT_FALSE(error.empty());
}

TEST(ProjectTemplate, RefusesADirectoryThatIsNotATemplate)
{
    const TemplateRoot fixture;
    ProjectDescriptor descriptor;
    std::string error;
    EXPECT_FALSE(ProjectDescriptor::CreateFromTemplate(
        (fixture.Root / "nothing").string(), (fixture.Root / "out").string(), "", descriptor,
        &error));
}

#ifndef _WIN32
TEST(ProjectTemplate, AFolderThatCannotBeReadIsAFailureNotAShorterProject)
{
    const TemplateRoot fixture;
    const std::filesystem::path sources = fixture.Template / "src";
    std::filesystem::permissions(sources, std::filesystem::perms::none);
    std::error_code ec;
    const bool readsAnything = !std::filesystem::is_empty(sources, ec) && !ec;

    ProjectDescriptor descriptor;
    std::string error;
    const bool created = ProjectDescriptor::CreateFromTemplate(
        fixture.Template.string(), (fixture.Root / "partial").string(), "", descriptor, &error);
    std::filesystem::permissions(sources, std::filesystem::perms::owner_all);
    if (readsAnything)
        GTEST_SKIP() << "run by a user no permission stops";
    EXPECT_FALSE(created);
    EXPECT_NE(error.find("could not read"), std::string::npos) << error;
}
#endif
