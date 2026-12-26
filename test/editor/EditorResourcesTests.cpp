// The editor finds what it ships in the folder the environment names, else beside the
// engine's library.

#include "ScopedEnv.h"
#include "resources/EditorResources.h"

#include <assets/runtime/EngineContentRoot.h>

#include <gtest/gtest.h>

#include <filesystem>

TEST(EditorResources, ATestRunFindsWhatTheBuildShips)
{
    const ScopedEnv unset("SENCHA_EDITOR_RESOURCES", nullptr);
    EXPECT_EQ(EditorUiRoot(), ShippedFolder() / "editor/ui.spak");
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorUiRoot()));
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorUiSources() / "shell.rml"));
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorThemeDirectory() / "workstation.json"));
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorBrandingDirectory() / "kyusu-icon.png"));
    EXPECT_TRUE(std::filesystem::is_regular_file(EditorMeshDirectory() / "camera.glb"));
}

// Taken as given, so a wrong name shows as missing files and not as another copy's.
TEST(EditorResources, TheEnvironmentNamesSourcesToMountInstead)
{
    const ScopedEnv named("SENCHA_EDITOR_RESOURCES", "/no/such/folder");
    EXPECT_EQ(EditorThemeDirectory(), "/no/such/folder/themes");
    EXPECT_EQ(EditorUiRoot(), "/no/such/folder/ui");
    EXPECT_EQ(EditorUiSources(), EditorUiRoot());
}
