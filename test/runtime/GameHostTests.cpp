#include "../support/ScopedEnv.h"
#include "../support/TemporaryFolder.h"

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/GameHost.h>
#include <app/ShippedGame.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <csignal>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace
{
    // A game that decides for itself everything a launch decides.
    class AssertiveGame final : public Game
    {
    public:
        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.App = { .Name = "Assertive", .Version = "its own" };
            ctx.Config.Window.Width = 640;
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::Vulkan;
            ctx.Config.Console.UiEnabled = true;
            ctx.Config.Console.SettingsRoot = "/its/settings";
            ctx.Config.Debug.LogRoot = "/its/logs";
            ctx.Config.Runtime.SavesRoot = "/its/saves";
            ctx.Config.Runtime.ContentRoots = { "assets" };
            ctx.Config.Runtime.ApplicationShell = true;
            ctx.Config.Runtime.HasLocalPlayer = true;
            ctx.Config.Runtime.FixedTickRate = 30.0;
            ctx.Config.Runtime.TargetFps = 240.0;
        }
    };

    int RunHost(const LaunchDescriptor& launch, std::initializer_list<std::string> arguments,
                const std::function<void(Engine&)>& beforeRun = {})
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        std::vector<std::string> words{ "game", "--headless", "--logs", "none" };
        words.insert(words.end(), arguments);
        std::vector<char*> argv;
        for (std::string& word : words)
            argv.push_back(word.data());
        argv.push_back(nullptr);
        int count = static_cast<int>(words.size());
        const HostArguments flags = TakeHostArguments(count, argv.data());
        return RunGameHost(launch, flags, count, argv.data(), { .BeforeRun = beforeRun });
    }

    struct FrameCount
    {
        explicit FrameCount(int& frames) : Frames(frames) {}
        void FrameUpdate(FrameUpdateContext&) { ++Frames; }
        int& Frames;
    };

    int FramesRun(const LaunchDescriptor& launch, const std::string& limit, const std::function<void()>& beforeRun)
    {
        int frames = 0;
        EXPECT_EQ(RunHost(launch, { "+set", "app.exit_after_frames", limit },
                          [&](Engine& engine) {
                              engine.Schedule().Register<FrameCount>(frames);
                              beforeRun();
                          }), 0);
        return frames;
    }
}

TEST(GameHost, AGameCannotUndoItsLaunch)
{
    AssertiveGame game;
    const LaunchDescriptor launch{ .App = EngineAppConfig{ .Id = "tea", .Name = "Tea" }, .ContentRoots = { "/tea/assets" } };
    const EngineConfig config =
        ConfigureGameHost(game, launch, { .Headless = true, .Settings = "none", .Saves = "/saves", .Logs = "none" });

    EXPECT_EQ(config.App.Id, "tea");
    EXPECT_EQ(config.App.Name, "Tea");
    EXPECT_TRUE(config.App.Version.empty());
    EXPECT_EQ(config.Runtime.ContentRoots, launch.ContentRoots);
    EXPECT_TRUE(config.Console.SettingsRoot.empty());
    EXPECT_EQ(config.Runtime.SavesRoot, "/saves");
    EXPECT_TRUE(config.Debug.LogRoot.empty());
    EXPECT_EQ(config.Window.GraphicsApi, WindowGraphicsApi::None);
    EXPECT_FALSE(config.Console.UiEnabled);
    EXPECT_FALSE(config.Runtime.ApplicationShell);
    EXPECT_FALSE(config.Runtime.HasLocalPlayer);
    EXPECT_DOUBLE_EQ(config.Runtime.TargetFps, 60.0) << "two frames for each of the game's own ticks";
}

TEST(GameHost, WhatTheLaunchDoesNotDecideIsTheGames)
{
    AssertiveGame game;
    const EngineConfig config = ConfigureGameHost(game, {}, {});
    EXPECT_EQ(config.App.Name, "Assertive");
    EXPECT_EQ(config.App.Version, "its own");
    EXPECT_EQ(config.Window.Width, 640u);
    EXPECT_EQ(config.Window.GraphicsApi, WindowGraphicsApi::Vulkan);
    EXPECT_TRUE(config.Runtime.HasLocalPlayer);
    EXPECT_DOUBLE_EQ(config.Runtime.TargetFps, 240.0);
    EXPECT_TRUE(config.Runtime.ContentRoots.empty()) << "a game never says where its content is";
}

TEST(GameHost, TheEnvironmentOverridesWhatTheGameConfigures)
{
    const ScopedEnv size("SENCHA_WINDOW_SIZE", "320x200");
    AssertiveGame game;
    EXPECT_EQ(ConfigureGameHost(game, {}, {}).Window.Width, 320u);
}

TEST(GameHost, TheProgramsBuildIsStatedUnlessTheLaunchStatesOne)
{
    AssertiveGame game;
    const EngineConfig own = ConfigureGameHost(game, {}, {}, "9f3c21a");
    EXPECT_EQ(own.App.Build, "9f3c21a");
    EXPECT_EQ(own.App.Name, "Assertive") << "a build is no identity";

    const LaunchDescriptor launch{ .App = EngineAppConfig{ .Id = "tea", .Name = "Tea", .Build = "release-7" } };
    EXPECT_EQ(ConfigureGameHost(game, launch, {}, "9f3c21a").App.Build, "release-7");
}

TEST(GameHost, TheProgramIsToldWhyItDidNotStart)
{
    std::string why;
    std::vector<char*> none{ nullptr };
    EXPECT_EQ(RunGameHost({ .ContentRoots = { "/nowhere" } }, {}, 0, none.data(),
                          { .ReportFailure = [&why](const std::string& reason) { why = reason; } }), 1);
    EXPECT_NE(why.find("/nowhere"), std::string::npos) << why;
}

TEST(ShippedGame, WithNoDescriptorBesideItNamesTheFileAndEnds)
{
    std::string program = "game";
    std::string headless = "--headless";
    std::vector<char*> argv{ program.data(), headless.data(), nullptr };
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(RunShippedGame("9f3c21a", 2, argv.data()), 2);
    EXPECT_NE(::testing::internal::GetCapturedStderr().find("launch.json"), std::string::npos);
}

TEST(GameHost, AMissingContentRootIsNamedAndNothingStarts)
{
    const TemporaryFolder folder;
    folder.Write("folder.spak/file", "");
    folder.Write("plain", "");
    for (const char* root : { "nowhere", "nowhere.spak", "folder.spak", "plain" })
    {
        const std::string path = (folder.Folder / root).string();
        bool started = false;
        ::testing::internal::CaptureStderr();
        const int result = RunHost({ .Module = TEST_GAME_MODULE_PATH, .ContentRoots = { path } },
                                   { "+set", "app.exit_after_frames", "3" },
                                   [&started](Engine&) { started = true; });
        EXPECT_NE(::testing::internal::GetCapturedStderr().find(path), std::string::npos) << root;
        EXPECT_EQ(result, 1) << root;
        EXPECT_FALSE(started) << root;
    }
}

TEST(GameHost, AMissingModuleIsNamed)
{
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(RunHost({ .Module = "/nowhere/game.so" }, {}), 1);
    EXPECT_NE(::testing::internal::GetCapturedStderr().find("/nowhere/game.so"), std::string::npos);
}

TEST(GameHost, ALaunchThatNamesNoModuleIsRefused)
{
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(RunHost({}, {}), 1);
    EXPECT_NE(::testing::internal::GetCapturedStderr().find("No game module"), std::string::npos);
}

#if !defined(_WIN32)
TEST(GameHost, ASignalEndsARunAndTheNextOneStartsAfresh)
{
    void (*const before)(int) = std::signal(SIGTERM, SIG_IGN);
    const LaunchDescriptor launch{ .Module = TEST_GAME_MODULE_PATH };
    EXPECT_LT(FramesRun(launch, "1000", [] { std::raise(SIGTERM); }), 10) << "the signal ended it, and not the limit";
    EXPECT_GE(FramesRun(launch, "50", [] {}), 40) << "the last run's signal does not end this one";
    EXPECT_EQ(std::signal(SIGTERM, before), SIG_IGN) << "the handlers it found are back";
}
#endif
