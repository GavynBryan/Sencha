// The editor finds what it ships beside its code wherever it runs from: named by
// the environment, else in an install, else in the source tree it was built from.

#include "ScopedEnv.h"
#include "resources/EditorResources.h"

#include <assets/runtime/EngineContentRoot.h>

#include <gtest/gtest.h>

#include <filesystem>

namespace
{
    const std::filesystem::path kNowhere = std::filesystem::temp_directory_path() / "sencha_shipped_nowhere";
}

TEST(EditorResources, ATestRunFindsTheSourceTreesResources)
{
    EXPECT_EQ(EditorUiDirectory(), std::filesystem::path(SENCHA_REPO_ROOT) / "editor" / "ui");
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorBrandingDirectory() / "kyusu-icon.png"));
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorMeshDirectory() / "camera.glb"));
}

TEST(EditorResources, TheEnvironmentNamesAnotherCopy)
{
    const std::filesystem::path copy = std::filesystem::temp_directory_path() / "sencha_editor_resources";
    std::filesystem::create_directories(copy);
    const ScopedEnv named("SENCHA_EDITOR_RESOURCES", copy.string().c_str());
    EXPECT_EQ(EditorThemeDirectory(), copy / "themes");
    std::filesystem::remove_all(copy);
}

TEST(ShippedDirectory, IsEmptyWhenNothingIsThere)
{
    const ScopedEnv unset("SENCHA_SHIPPED_NOWHERE", kNowhere.string().c_str());
    EXPECT_TRUE(ShippedDirectory("SENCHA_SHIPPED_NOWHERE", "nowhere", kNowhere).empty());
}

TEST(ShippedDirectory, AnOverrideThatIsNotThereFallsThrough)
{
    const ScopedEnv missing("SENCHA_SHIPPED_NOWHERE", kNowhere.string().c_str());
    const std::filesystem::path source = std::filesystem::path(SENCHA_REPO_ROOT) / "editor";
    EXPECT_EQ(ShippedDirectory("SENCHA_SHIPPED_NOWHERE", "nowhere", source), source);
}
