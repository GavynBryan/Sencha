#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <app/VocabularyCommands.h>
#include <assets/cook/ContentManifestCook.h>
#include <audio/AudioSourceRuntime.h>
#include <core/assets/AssetStoreTable.h>
#include <core/console/ConsoleService.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <equipment/EquipmentComponents.h>
#include <equipment/EquipmentLayout.h>
#include <equipment/EquipmentSystem.h>
#include <inventory/ItemDefinition.h>
#include <inventory/InventorySystem.h>
#include <recording/PlayRecordingReader.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <format>
#include <string>
#include <vector>

//=============================================================================
// The engine without a game.
//
// Every hook empty, no components registered, no systems, no participants, no
// map: the process still composes its content stack, mounts what it was
// configured to mount, runs frames, and shuts down clean. This is the floor a
// starter template stands on, and the thing that regresses first when engine
// code quietly starts depending on what a game happens to do.
//=============================================================================
namespace
{
    // Stops the run without the game registering a system of its own, so the
    // empty game stays literally empty.
    struct FrameCounterSystem
    {
        Engine* Host = nullptr;
        int* Frames = nullptr;
        // Observed during the run rather than after: the resource is withdrawn
        // at teardown, so a check afterwards cannot tell "published then
        // withdrawn" from "never published".
        bool* SawAssetStores = nullptr;
        bool* SawMixFader = nullptr;
        int StopAfterFrames = 8;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            if (SawAssetStores != nullptr
                && ctx.Entities.TryGetResource<AssetStoreTable>() != nullptr)
            {
                *SawAssetStores = true;
            }
            const AudioSourceRuntime* audio = ctx.Entities.TryGetResource<AudioSourceRuntime>();
            if (SawMixFader != nullptr && audio != nullptr && audio->Mix != nullptr)
                *SawMixFader = true;
            if (Frames == nullptr)
                return;
            ++*Frames;
            if (*Frames >= StopAfterFrames && Host != nullptr)
                Host->RequestExit();
        }
    };

    // Empty in every hook a game can implement. The one system it registers is
    // the test's own stop condition, which the engine does not know about.
    class EmptyGame final : public Game
    {
    public:
        explicit EmptyGame(std::vector<std::string> roots)
            : Roots(std::move(roots))
        {
        }

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 1000.0;
            ctx.Config.Runtime.FixedTickRate = 120.0;
            ctx.Config.Runtime.ContentRoots = Roots;
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            FrameCounterSystem& system = ctx.Schedule.Register<FrameCounterSystem>();
            system.Host = &GetEngine();
            system.Frames = &Frames;
            system.SawAssetStores = &SawAssetStores;
            system.SawMixFader = &SawMixFader;
        }

        void OnShutdown(GameShutdownContext&) override
        {
            // The stack is still up here: this is the span in which a game is
            // allowed to hold references into it, and the last moment it may.
            MountedRootCount = GetEngine().Content().Roots().size();
            for (const std::string& line : AskAtTheEnd)
                Answers.push_back(GetEngine().Console().ExecuteLine(line));
        }

        std::vector<std::string> Roots;
        int Frames = 0;
        bool SawAssetStores = false;
        bool SawMixFader = false;
        std::size_t MountedRootCount = 0;
        std::vector<std::string> AskAtTheEnd;
        std::vector<ConsoleResult> Answers;
    };

    // A content root with nothing in it: the shape a new project has before
    // anything is authored, and the one an engine test can rely on existing.
    class EmptyRoot
    {
    public:
        EmptyRoot()
            : Path(std::filesystem::temp_directory_path() / "sencha-empty-game-root")
        {
            std::filesystem::remove_all(Path);
            std::filesystem::create_directories(Path);
        }

        ~EmptyRoot()
        {
            std::error_code ec;
            std::filesystem::remove_all(Path, ec);
        }

        [[nodiscard]] std::string String() const { return Path.string(); }

    private:
        std::filesystem::path Path;
    };
}

TEST(EmptyGameBoot, AGameThatDoesNothingStillBootsMountsAndFrames)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const EmptyRoot root;
    Application app(0, nullptr);
    EmptyGame game({ root.String() });

    EXPECT_EQ(app.Run(game), 0);
    EXPECT_GE(game.Frames, 8);
    // The configured root, plus the engine's own content. The shell ships a
    // default pause document and the face it draws with, mounted first so any
    // configured root replaces it -- which is also why a game that ships nothing
    // still has a menu. The engine invents no root beyond that one, and never
    // asks the game for any.
    EXPECT_EQ(game.MountedRootCount, 2u)
        << "the engine mounts what it was configured to mount plus its own content";
    EXPECT_TRUE(game.SawAssetStores)
        << "the asset stores are published before the first frame, not by the game";
    EXPECT_TRUE(game.SawMixFader) << "and so is what fades its mix states";
}

// How an editor has a play session record itself.
TEST(EmptyGameBoot, ARecordingAskedForOnTheCommandLineIsMade)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const EmptyRoot root;
    std::string program = "app";
    std::string start = "+recording.start";
    std::string file = (std::filesystem::path(root.String()) / "play.playrec").string();
    std::vector<char*> arguments{ program.data(), start.data(), file.data(), nullptr };
    Application app(3, arguments.data());
    EmptyGame game({ root.String() });
    ASSERT_EQ(app.Run(game), 0);

    std::vector<std::byte> bytes;
    ASSERT_TRUE(ReadFileBytes(file, bytes));
    PlayRecordingReader recording;
    recording.Read(BytesAsText(bytes));
    EXPECT_EQ(recording.Problem(), "");
    EXPECT_TRUE(recording.HasBegun());
    EXPECT_DOUBLE_EQ(recording.TickSeconds(), 1.0 / 120.0);
}

TEST(EmptyGameBoot, TheConsoleSaysWhichMountAnAssetIsReadFrom)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const EmptyRoot root;
    const std::filesystem::path replacement = std::filesystem::path(root.String()) / "animation" / "engine.facts.sdata";
    std::filesystem::create_directories(replacement.parent_path());
    std::filesystem::copy_file(std::filesystem::path(SENCHA_REPO_ROOT) / "engine/assets/animation/engine.facts.sdata", replacement);
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(root.String(), logging.GetLogger<EmptyGame>()));

    Application app(0, nullptr);
    EmptyGame game({ root.String() });
    game.AskAtTheEnd = { "content.mounts", "content.which animation/engine.facts.sdata", "content.which animation/absent.sdata" };
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_EQ(game.Answers.size(), 3u);

    const ConsoleResult& mounts = game.Answers[0];
    EXPECT_TRUE(mounts.Succeeded());
    ASSERT_EQ(mounts.Output.size(), 4u) << "a heading, what no mount holds, the engine's, and the game's";
    EXPECT_NE(mounts.Output[3].Text.find(root.String()), std::string::npos) << mounts.Output[3].Text;

    const ConsoleResult& which = game.Answers[1];
    EXPECT_TRUE(which.Succeeded());
    ASSERT_EQ(which.Output.size(), 2u);
    EXPECT_NE(which.Output[0].Text.find(root.String()), std::string::npos) << which.Output[0].Text;
    EXPECT_EQ(which.Output[1].Text.find(root.String()), std::string::npos) << which.Output[1].Text;

    EXPECT_FALSE(game.Answers[2].Succeeded());
}

// The stack is the engine's for a bounded span, and the world stops naming it
// when that span ends. The engine is driven directly here rather than through
// Application, which destroys it inside Run and leaves nothing to inspect.
//
// Under ASan this is also the check that catches a consumer left connected to a
// destroyed cache.
TEST(EmptyGameBoot, TheContentStackIsWithdrawnFromTheWorldAtShutdown)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const EmptyRoot root;
    EmptyGame game({ root.String() });

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    ASSERT_TRUE(game.SawAssetStores);

    // Run has returned, so the caches are gone; a table still naming them is a
    // dangling read waiting to happen.
    const AssetStoreTable& stores =
        engine.World().Entities().GetResource<AssetStoreTable>();
    EXPECT_EQ(stores.Find(AssetType::StaticMesh, AssetArity::Single), nullptr);
    EXPECT_EQ(stores.Find(AssetType::Material, AssetArity::Single), nullptr);

    engine.Shutdown();
}

// A content root full of a game's assets, mounted by an engine with no game
// module at all. Nothing about scanning, classifying, or resolving content
// needs the game that authored it.
TEST(EmptyGameBoot, TheEngineMountsAGamesContentWithoutTheGame)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const std::filesystem::path templateAssets =
        std::filesystem::path(SENCHA_REPO_ROOT) / "templates" / "fps" / "assets";
    ASSERT_TRUE(std::filesystem::is_directory(templateAssets));

    Application app(0, nullptr);
    EmptyGame game({ templateAssets.string() });

    EXPECT_EQ(app.Run(game), 0);
    EXPECT_GE(game.Frames, 8);
}

namespace
{
    struct GiveProbe
    {
        Engine* Host = nullptr;
        std::string Answer;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            if (Host == nullptr || !Answer.empty())
                return;
            const EntityId into = ctx.Entities.CreateEntity();
            const std::vector<std::string> line{ "inventory.give",
                                                 std::format("into={}:{}", into.Index, into.Generation),
                                                 "definition=items/key.sdata" };
            const ConsoleResult result = RunVerbCommand(
                VocabularyConsoleTarget{ .Entities = ctx.Entities,
                                         .Verbs = Host->TryVerbs(),
                                         .Queries = Host->TryAuthoredQueries() },
                line);
            for (const ConsoleOutputEntry& output : result.Output)
                Answer += output.Text;
        }
    };
}

TEST(EmptyGameBoot, AGameThatInstallsNoKitCarriesNoInventoryOrEquipment)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const EmptyRoot root;
    EmptyGame game({ root.String() });

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    GiveProbe& probe = engine.Schedule().Register<GiveProbe>();
    probe.Host = &engine;
    ASSERT_EQ(engine.Run(game), 0);

    const World& world = engine.World().Entities();
    EXPECT_FALSE(world.HasResource<ItemRegistry>());
    EXPECT_FALSE(world.HasResource<EquipmentRecordLists>());
    EXPECT_FALSE(world.HasResource<EquipmentLayoutRegistry>());
    EXPECT_FALSE(engine.Schedule().Has<InventorySystem>());
    EXPECT_FALSE(engine.Schedule().Has<EquipmentSystem>());
    EXPECT_EQ(probe.Answer, "inventory.give: no implementation");

    engine.Shutdown();
}
