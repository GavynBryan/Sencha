#include <gtest/gtest.h>

#include <platform/UserPaths.h>

#include "support/ScopedEnv.h"

// One owner for "where do a user's settings and saves live". The console's
// settings archive, the save slots and the launcher's project catalog build on
// it, so the rule is pinned once here.

#if defined(_WIN32)

TEST(UserPaths, SettingsRoamAndSavesStayOnTheMachine)
{
    ScopedEnv roaming("APPDATA", "C:\\Users\\tea\\AppData\\Roaming");
    ScopedEnv local("LOCALAPPDATA", "C:\\Users\\tea\\AppData\\Local");
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("C:/Users/tea/AppData/Roaming"));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("C:/Users/tea/AppData/Local"));
}

// A Unix-like shell sets HOME; the game finds the same files from the desktop.
TEST(UserPaths, AShellsHomeDoesNotMoveThem)
{
    const std::filesystem::path config = UserConfigDirectory();
    const std::filesystem::path data = UserDataDirectory();
    EXPECT_TRUE(config.is_absolute()) << config;
    EXPECT_TRUE(data.is_absolute()) << data;
    ScopedEnv home("HOME", "C:\\sencha-home");
    ScopedEnv xdgConfig("XDG_CONFIG_HOME", "C:\\sencha-xdg");
    ScopedEnv xdgData("XDG_DATA_HOME", "C:\\sencha-xdg");
    EXPECT_EQ(UserConfigDirectory(), config);
    EXPECT_EQ(UserDataDirectory(), data);
}

TEST(UserPaths, NeitherFallsBackToTheWorkingDirectory)
{
    ScopedEnv roaming("APPDATA", nullptr);
    ScopedEnv local("LOCALAPPDATA", nullptr);
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("."));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("."));
}

#else

TEST(UserPaths, XdgWinsOverHome)
{
    ScopedEnv config("XDG_CONFIG_HOME", "/tmp/sencha-xdg");
    ScopedEnv data("XDG_DATA_HOME", "/tmp/sencha-xdg-data");
    ScopedEnv home("HOME", "/tmp/sencha-home");
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("/tmp/sencha-xdg"));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("/tmp/sencha-xdg-data"));
}

TEST(UserPaths, HomeIsUsedWhenXdgIsUnset)
{
    ScopedEnv config("XDG_CONFIG_HOME", nullptr);
    ScopedEnv data("XDG_DATA_HOME", nullptr);
    ScopedEnv home("HOME", "/tmp/sencha-home");
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("/tmp/sencha-home/.config"));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("/tmp/sencha-home/.local/share"));
}

TEST(UserPaths, AnEmptyVariableCountsAsUnset)
{
    ScopedEnv config("XDG_CONFIG_HOME", "");
    ScopedEnv data("XDG_DATA_HOME", "");
    ScopedEnv home("HOME", "/tmp/sencha-home");
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("/tmp/sencha-home/.config"));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("/tmp/sencha-home/.local/share"));
}

TEST(UserPaths, NeitherFallsBackToTheWorkingDirectory)
{
    ScopedEnv config("XDG_CONFIG_HOME", nullptr);
    ScopedEnv data("XDG_DATA_HOME", nullptr);
    ScopedEnv home("HOME", nullptr);
    EXPECT_EQ(UserConfigDirectory(), std::filesystem::path("."));
    EXPECT_EQ(UserDataDirectory(), std::filesystem::path("."));
}

#endif
