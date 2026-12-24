#include "ScriptedGame.h"

#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"

#include "../support/CapturedLog.h"
#include "../support/NavigationSettingsFixture.h"

#include <app/Engine.h>
#include <app/LoadedLevel.h>
#include <assets/cook/ContentManifestCook.h>
#include <core/assets/AssetRef.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>
#include <navigation/ZoneNavigation.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <semaphore>
#include <string>
#include <string_view>
#include <utility>

namespace
{
namespace fs = std::filesystem;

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

class ZoneSidecarLoadTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_sidecar_load_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name()) + "_"
               + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        WriteText("materials/dev/gray.smat", "{}");
        WriteTestNavigationSettings(Root);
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
        return ScriptedGame::Run([&](EngineRuntimeConfig& config) { config.ContentRoots = { Root.generic_string() }; },
                                 std::move(script), std::move(start));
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
        [](ScriptedGame& game) { EXPECT_TRUE(game.Level().LoadWorld("test", std::nullopt).Succeeded()); });
    EXPECT_EQ(left, CollisionCount{});
}

TEST_F(ZoneSidecarLoadTest, EveryFailedLoadIsLogged)
{
    WriteText(".cooked/levels/broken.smap", "not a scene");
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(Root, logging.GetLogger<ZoneSidecarLoadTest>()));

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

TEST_F(ZoneSidecarLoadTest, AWorldCountsAsCookedOnlyAsAnAsset)
{
    WriteText("worlds/hall.sworld", "{}");
    WriteText(".cooked/worlds/hall.sworld.json", "{}");
    ASSERT_NO_FATAL_FAILURE(CookWorldWithAZoneFloor());

    (void)Run([&](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        EXPECT_TRUE(level.IsCooked({ .Kind = LevelKind::World, .Name = "test" }));
        EXPECT_FALSE(level.IsCooked({ .Kind = LevelKind::Scene, .Name = "test" }));
        EXPECT_FALSE(level.IsCooked({ .Kind = LevelKind::World, .Name = "hall" }));
        const ConsoleResult refused = level.LoadWorld("hall", std::nullopt);
        EXPECT_FALSE(refused.Succeeded());
        EXPECT_NE(refused.Output.at(0).Text.find("cook the world first"), std::string::npos) << refused.Output.at(0).Text;
        return ScriptedGame::Step::Done;
    });
}
