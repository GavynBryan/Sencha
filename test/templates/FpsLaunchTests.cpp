#include "../support/TemporaryFolder.h"

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/GameHost.h>
#include <app/LoadedLevel.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The template as a shipped game runs: from the descriptor beside it, its packages alone, and a working
// directory that has nothing to do with it.
#if !defined(TEST_FPS_MODULE_PATH) || !defined(TEST_FPS_PACKAGES)
TEST(FpsLaunch, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    struct Seen
    {
        bool LevelLoaded = false;
        std::string Name;
        std::vector<std::string> ContentRoots;
    };

    struct WatchTheLevel
    {
        WatchTheLevel(Engine& host, Seen& seen) : Host(host), Saw(seen) {}

        void FrameUpdate(FrameUpdateContext&)
        {
            Saw.LevelLoaded = Host.Level().IsLoaded();
            Saw.Name = Host.Config().App.Name;
            Saw.ContentRoots = Host.Config().Runtime.ContentRoots;
            if (Saw.LevelLoaded)
                Host.RequestExit();
        }

        Engine& Host;
        Seen& Saw;
    };

    struct WorkingDirectory
    {
        explicit WorkingDirectory(const std::filesystem::path& folder) { std::filesystem::current_path(folder); }
        ~WorkingDirectory() { std::filesystem::current_path(Before); }
        const std::filesystem::path Before = std::filesystem::current_path();
    };
}

TEST(FpsLaunch, AGameStartedFromElsewhereRunsWhatItsDescriptorNames)
{
    const TemporaryFolder game;
    std::filesystem::create_directory(game.Folder / "elsewhere");
    for (const char* package : { "shared.spak", "client.spak" })
        std::filesystem::create_symlink(std::filesystem::path(TEST_FPS_PACKAGES) / package, game.Folder / package);
    std::filesystem::create_symlink(TEST_FPS_MODULE_PATH, game.Folder / "game.so");
    game.Write("launch.json", R"({ "app": { "id": "range", "name": "The Range", "version": "1.0" }, "module": "game.so",
                                   "content": [ "shared.spak", "client.spak" ] })");
    const WorkingDirectory elsewhere(game.Folder / "elsewhere");

    std::string error;
    const std::optional<LaunchDescriptor> launch = ReadLaunchDescriptor(game.Folder / "launch.json", error);
    ASSERT_TRUE(launch.has_value()) << error;

    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    std::vector<std::string> words{ "game", "--headless", "--logs", "none", "+world", "traversal3",
                                    "+set", "app.exit_after_frames", "20000" };
    std::vector<char*> argv;
    for (std::string& word : words)
        argv.push_back(word.data());
    argv.push_back(nullptr);

    int count = static_cast<int>(words.size());
    const HostArguments flags = TakeHostArguments(count, argv.data());
    Seen seen;
    EXPECT_EQ(RunGameHost(*launch, flags, count, argv.data(),
                          { .BeforeRun = [&seen](Engine& engine) { engine.Schedule().Register<WatchTheLevel>(engine, seen); } }), 0);
    EXPECT_TRUE(seen.LevelLoaded);
    EXPECT_EQ(seen.Name, "The Range");
    EXPECT_EQ(seen.ContentRoots, launch->ContentRoots);
    EXPECT_TRUE(std::filesystem::is_empty(game.Folder / "elsewhere")) << "nothing is written where it was started";
}
#endif
