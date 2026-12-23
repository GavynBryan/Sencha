#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"

#include "../support/CapturedLog.h"

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/LoadedLevel.h>
#include <core/assets/AssetRef.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <jobs/AsyncTaskQueue.h>
#include <navigation/ZoneNavigation.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <semaphore>
#include <string>
#include <string_view>
#include <utility>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kNavigationSettings = R"({
    "type": "navigation.settings", "version": 1,
    "data": {
        "profiles": [ { "tag": "navigation.profile.humanoid", "radius": 0.3,
                        "height": 1.8, "max_slope_degrees": 45, "max_climb": 0.35,
                        "cell_size": 0.2, "cell_height": 0.1, "tile_cells": 40 } ],
        "areas": [] } })";

// Keeps the cooked files out of reach except while the owner thread waits in RunQueuedWork, so a read on the
// owner thread fails. Holds the one task thread between turns.
class CookedFilesForTaskThreadOnly
{
public:
    CookedFilesForTaskThreadOnly(AsyncTaskQueue& tasks, fs::path cooked)
        : Tasks(tasks)
        , Cooked(std::move(cooked))
        , Hidden(Cooked.string() + ".hidden")
    {
        HoldTaskThread();
        fs::rename(Cooked, Hidden);
    }

    ~CookedFilesForTaskThreadOnly()
    {
        fs::rename(Hidden, Cooked);
        Continue.release();
    }

    void RunQueuedWork()
    {
        fs::rename(Hidden, Cooked);
        Continue.release();
        HoldTaskThread();
        fs::rename(Cooked, Hidden);
    }

private:
    // The queue is first in, first out: once this task holds the thread, everything queued before it has run.
    void HoldTaskThread()
    {
        (void)Tasks.Submit<int>(
            [this] {
                Held.release();
                Continue.acquire();
                return 0;
            },
            [](int) {});
        Held.acquire();
    }

    AsyncTaskQueue& Tasks;
    fs::path Cooked;
    fs::path Hidden;
    std::binary_semaphore Held{ 0 };
    std::binary_semaphore Continue{ 0 };
};

// What a level's collision has put in the world and the shape cache.
struct CollisionCount
{
    std::size_t Colliders = 0;
    std::size_t Shapes = 0;

    bool operator==(const CollisionCount&) const = default;
};

// A headless game whose frames run a test's script until it returns Done, and which then unloads its level.
class ScriptedGame final : public Game
{
public:
    enum class Step
    {
        Again,
        Done,
    };
    using Script = std::function<Step(ScriptedGame&)>;
    using Start = std::function<void(LoadedLevel&)>;
    using Game::GetEngine;

    ScriptedGame(fs::path root, Script script, Start start)
        : Root(std::move(root))
        , Frame(std::move(script))
        , AtStart(std::move(start))
    {
    }

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
        ctx.Config.Runtime.ContentRoots = { Root.generic_string() };
    }

    // Before the game's systems are registered, so before the engine connects collision.
    void OnStart(GameStartupContext&) override
    {
        if (AtStart)
            AtStart(Level());
    }

    void OnRegisterComponents(ComponentRegistrar& registrar) override { RegisterPhysicsComponents(registrar); }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        RegisterPhysics(ctx.Schedule);
        Physics = ctx.Schedule.Get<PhysicsStepSystem>();
        ctx.Schedule.Register<FrameHook>().Host = this;
    }

    void OnShutdown(GameShutdownContext&) override
    {
        Level().Unload();
        LeftByUnload = CountCollision();
        AcousticsLeftByUnload = Acoustics() != nullptr ? Acoustics()->Count() : 0;
    }

    LoadedLevel& Level() { return GetEngine().Level(); }

    [[nodiscard]] int FramesRun() const { return Frames; }

    // Null when no level this game loaded had any.
    const AcousticZones* Acoustics() { return GetEngine().World().Entities().TryGetResource<AcousticZones>(); }

    CollisionCount CountCollision()
    {
        CollisionCount count{ .Colliders = 0, .Shapes = Physics->GetShapeCache().Count() };
        Query<Read<Collider>> colliders(GetEngine().World().Entities());
        colliders.ForEachChunk([&](auto& chunk) { count.Colliders += chunk.Count(); });
        return count;
    }

    const fs::path Root;
    CollisionCount LeftByUnload;
    std::size_t AcousticsLeftByUnload = 0;

private:
    struct FrameHook
    {
        ScriptedGame* Host = nullptr;
        void FrameUpdate(FrameUpdateContext&) { Host->RunFrame(); }
    };

    void RunFrame()
    {
        constexpr int kFrameLimit = 2000;
        const bool stuck = ++Frames > kFrameLimit;
        EXPECT_FALSE(stuck) << "the script never finished";
        if (stuck || Frame(*this) == Step::Done)
        {
            Frame = nullptr;
            GetEngine().RequestExit();
        }
    }

    Script Frame;
    Start AtStart;
    PhysicsStepSystem* Physics = nullptr;
    int Frames = 0;
};

class ZoneSidecarLoadTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        Root = fs::temp_directory_path()
            / ("sencha_sidecar_load_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name()) + "_"
               + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        WriteText("materials/dev/gray.smat", "{}");
        WriteText("data/navigation.sdata", kNavigationSettings);
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    void WriteText(const fs::path& relative, std::string_view text)
    {
        fs::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative, std::ios::trunc) << text;
    }

    void CookFloor()
    {
        LoggingProvider logging;
        EditorDocument doc(logging);
        doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrush(Vec3d{ 5, -0.5f, 5 }, Vec3d{ 5, 0.5f, 5 });
        const fs::path level = Root / "levels/nav.json";
        fs::create_directories(level.parent_path());
        ASSERT_TRUE(doc.SaveAs(level.generic_string()));
        const DocumentCookResult cooked = CookDocument(level, Root, 16.0);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
    }

    void CookWorldWithAWorldSceneFloor()
    {
        CookWorldWithAFloorIn([](WorldDocument& world) -> EditorDocument& { return world.WorldSceneDocument(); });
    }

    void CookWorldWithAZoneFloor()
    {
        CookWorldWithAFloorIn([](WorldDocument& world) -> EditorDocument& { return world.FocusDocument(); });
    }

    void CookWorldWithAFloorIn(EditorDocument& (*documentOf)(WorldDocument&))
    {
        LoggingProvider logging;
        WorldDocument world(logging);
        world.NewWorld("TestWorld");
        documentOf(world).GetScene().CreateBrush(Vec3d{ 5, -0.5f, 5 }, Vec3d{ 5, 0.5f, 5 });
        ASSERT_TRUE(world.SaveWorldAs((Root / "test.sworld").string()));
        const WorldCookResult cooked = CookWorld(world, Root, 16.0, logging, nullptr);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
    }

    // One frame of a load whose files only the task thread can reach, until the zone is attached.
    static ScriptedGame::Step AttachPlayZone(ScriptedGame& game, std::optional<CookedFilesForTaskThreadOnly>& cookedFiles)
    {
        LoadedLevel& level = game.Level();
        // Given up on well before Run is, which would wait for ever on the task thread held here.
        if (level.Residency() == LevelResidency::Loading && game.FramesRun() < 200)
        {
            cookedFiles->RunQueuedWork();
            return ScriptedGame::Step::Again;
        }
        cookedFiles.reset();
        EXPECT_EQ(level.Residency(), LevelResidency::Resident);
        EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 1, .Shapes = 1 }));
        EXPECT_NE(FindZoneNavigation(game.GetEngine().World(), level.PlayZone()), nullptr);
        EXPECT_NE(game.Acoustics(), nullptr);
        if (const LoadedAcousticZone* loaded =
                game.Acoustics() != nullptr ? game.Acoustics()->Find(level.PlayZone()) : nullptr)
            EXPECT_NE(FindAcousticNode(loaded->Zone, Vec3d(5.0f, 1.0f, 5.0f)), kNoAcousticNode);
        else
            ADD_FAILURE() << "the zone has no acoustics";
        return ScriptedGame::Step::Done;
    }

    // The collision still there once the level has been unloaded.
    CollisionCount Run(ScriptedGame::Script script, ScriptedGame::Start start = {})
    {
        ScriptedGame game(Root, std::move(script), std::move(start));
        Application app(0, nullptr);
        EXPECT_EQ(app.Run(game), 0);
        EXPECT_EQ(game.AcousticsLeftByUnload, 0u);
        return game.LeftByUnload;
    }

    fs::path Root;
};
} // namespace

TEST_F(ZoneSidecarLoadTest, AttachingAZoneReadsNoFileOnTheOwnerThread)
{
    ASSERT_NO_FATAL_FAILURE(CookFloor());

    std::optional<CookedFilesForTaskThreadOnly> cookedFiles;
    const CollisionCount left = Run([&](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        if (!level.IsLoaded())
        {
            cookedFiles.emplace(game.GetEngine().Tasks(), Root / ".cooked");
            EXPECT_TRUE(level.LoadScene("levels/nav").Succeeded());
        }
        return AttachPlayZone(game, cookedFiles);
    });
    EXPECT_EQ(left, CollisionCount{});
}

TEST_F(ZoneSidecarLoadTest, ALevelWhoseAcousticsAreMissingOrBrokenLoadsWithoutThem)
{
    ASSERT_NO_FATAL_FAILURE(CookFloor());
    const auto loadedWithoutAny = [&] {
        CapturedLog* log = nullptr;
        std::size_t complaints = 0;
        (void)Run([&](ScriptedGame& game) {
            LoadedLevel& level = game.Level();
            if (log == nullptr)
            {
                log = &game.GetEngine().Logging().AddSink<CapturedLog>();
                EXPECT_TRUE(level.LoadScene("levels/nav").Succeeded());
            }
            if (level.Residency() == LevelResidency::Loading)
                return ScriptedGame::Step::Again;
            EXPECT_EQ(level.Residency(), LevelResidency::Resident);
            EXPECT_NE(FindZoneNavigation(game.GetEngine().World(), level.PlayZone()), nullptr);
            EXPECT_TRUE(game.Acoustics() == nullptr || game.Acoustics()->Count() == 0);
            complaints = log->Count(LogLevel::Error, "acoustics.sacoustic' was not loaded");
            return ScriptedGame::Step::Done;
        });
        return complaints;
    };
    WriteText(".cooked/levels/nav/acoustics.sacoustic", "not acoustics");
    EXPECT_EQ(loadedWithoutAny(), 1u);
    fs::remove(Root / ".cooked/levels/nav/acoustics.sacoustic");
    EXPECT_EQ(loadedWithoutAny(), 1u);
}

TEST_F(ZoneSidecarLoadTest, StreamingAWorldsZoneReadsNoFileOnTheOwnerThread)
{
    ASSERT_NO_FATAL_FAILURE(CookWorldWithAZoneFloor());

    std::optional<CookedFilesForTaskThreadOnly> cookedFiles;
    const CollisionCount left = Run([&](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        if (!level.IsLoaded())
        {
            EXPECT_TRUE(level.LoadWorld("test", std::nullopt).Succeeded());
            cookedFiles.emplace(game.GetEngine().Tasks(), Root / ".cooked");
        }
        return AttachPlayZone(game, cookedFiles);
    });
    EXPECT_EQ(left, CollisionCount{});
}

TEST_F(ZoneSidecarLoadTest, UnloadingAWorldLetsGoOfItsWorldScenesCollision)
{
    ASSERT_NO_FATAL_FAILURE(CookWorldWithAWorldSceneFloor());

    const CollisionCount left = Run([&](ScriptedGame& game) {
        EXPECT_TRUE(game.Level().LoadWorld("test", std::nullopt).Succeeded());
        EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 1, .Shapes = 1 })) << "its world scene's, at once";
        return ScriptedGame::Step::Done;
    });
    EXPECT_EQ(left, CollisionCount{});
}

// A world the game loads as it starts arrives before physics is registered.
TEST_F(ZoneSidecarLoadTest, AWorldScenesCollisionWaitsForPhysics)
{
    ASSERT_NO_FATAL_FAILURE(CookWorldWithAWorldSceneFloor());

    const CollisionCount left = Run(
        [&](ScriptedGame& game) {
            EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 1, .Shapes = 1 }));
            return ScriptedGame::Step::Done;
        },
        [](LoadedLevel& level) { EXPECT_TRUE(level.LoadWorld("test", std::nullopt).Succeeded()); });
    EXPECT_EQ(left, CollisionCount{});
}

TEST_F(ZoneSidecarLoadTest, EveryFailedLoadIsLogged)
{
    WriteText(".cooked/levels/broken.smap", "not a scene");

    CapturedLog* log = nullptr;
    std::size_t logged = 0;
    int failures = 0;
    (void)Run([&](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        if (log == nullptr)
            log = &game.GetEngine().Logging().AddSink<CapturedLog>();
        if (level.Residency() == LevelResidency::Loading)
            return ScriptedGame::Step::Again;
        if (level.Residency() == LevelResidency::Failed && ++failures == 2)
        {
            logged = log->Count(LogLevel::Error, "failed to load");
            return ScriptedGame::Step::Done;
        }
        EXPECT_TRUE(level.LoadScene("levels/broken").Succeeded());
        return ScriptedGame::Step::Again;
    });
    EXPECT_EQ(logged, 2u);
}
