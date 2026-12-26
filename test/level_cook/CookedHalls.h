#pragma once

#include "ScriptedGame.h"

#include "cook/WorldCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/WorldDocument.h"

#include "../support/CapturedLog.h"
#include "../support/NavigationSettingsFixture.h"

#include <app/Engine.h>
#include <app/LoadedLevel.h>
#include <assets/cook/ContentManifestCook.h>
#include <core/logging/LoggingProvider.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <jobs/AsyncTaskQueue.h>
#include <navigation/ZoneNavigation.h>
#include <render/IrradianceVolumeComponent.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <utility>
#include <vector>

// A content root holding the cook of a world with a world scene and two zones, 100 m apart, each a
// floor to stand on with light probes over it. It goes with this.
struct CookedHalls
{
    CookedHalls()
        : Root(std::filesystem::temp_directory_path() / ("sencha_halls_" + std::to_string(std::random_device{}())))
    {
        RegisterDocumentSerializers();
        std::filesystem::remove_all(Root);
        std::filesystem::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat") << R"({"version": 2})";
        WriteTestNavigationSettings(Root);

        LoggingProvider logging;
        WorldDocument world(logging);
        world.NewWorld("Halls");
        AddLitFloor(world.WorldSceneDocument(), 50);
        First = world.FocusZone();
        AddLitFloor(world.FocusDocument(), 5);
        Second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        EXPECT_TRUE(world.SetZoneBounds(First, Aabb3d::FromMinMax(Vec3d{ 0, -1, 0 }, Vec3d{ 10, 4, 10 })));
        EXPECT_TRUE(world.SetZoneBounds(Second, Aabb3d::FromMinMax(Vec3d{ 100, -1, 0 }, Vec3d{ 110, 4, 10 })));
        EXPECT_TRUE(world.SetFocusZone(Second));
        AddLitFloor(world.FocusDocument(), 105);
        EXPECT_TRUE(world.SaveWorldAs((Root / "test.sworld").string()));
        const WorldCookResult cooked = CookWorld(world, Root, logging, nullptr);
        EXPECT_TRUE(cooked.Success) << cooked.Error;
        EXPECT_TRUE(RefreshContentManifest(Root, logging.GetLogger<CookedHalls>()));
    }
    ~CookedHalls()
    {
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }
    CookedHalls(const CookedHalls&) = delete;
    CookedHalls& operator=(const CookedHalls&) = delete;

    static void AddLitFloor(EditorDocument& document, float x)
    {
        EditorScene& scene = document.GetScene();
        scene.CreateBrush(Vec3d{ x, -0.5f, 5 }, Vec3d{ 5, 0.5f, 5 });
        IrradianceVolumeComponent volume;
        volume.HalfExtents = Vec3d(1.0f, 1.0f, 1.0f);
        volume.CellSize = 1.0f;
        scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{ x, 2, 5 }), volume);
        document.MarkDirty();
    }

    std::filesystem::path Root;
    ZoneId First;
    ZoneId Second;
};

inline void ConfigureHalls(EngineRuntimeConfig& config, std::vector<std::string> contentRoots, int taskThreads)
{
    config.ContentRoots = std::move(contentRoots);
    config.AsyncTaskThreadCount = taskThreads;
    // Only the focus zone is wanted, and one that is not goes at once.
    config.StreamingHopCount = 0;
    config.StreamingLingerSeconds = 0.0;
}

// One frame of a load, until `zone` is the only one there.
inline bool HasSettledOn(ScriptedGame& game, ZoneId zone, ZoneId other)
{
    // With no task thread to do the work, this one does.
    if (AsyncTaskQueue& tasks = game.GetEngine().Tasks(); tasks.WorkerCount() == 0)
        (void)tasks.PumpWork();
    return game.Level().PlayZone() == zone && game.Level().Residency() == LevelResidency::Resident
        && game.GetEngine().World().FindZone(other) == nullptr;
}

// Loads the halls, then goes to the second zone and back, as each streams in and the other out.
class HallsWalk
{
public:
    HallsWalk(ZoneId first, ZoneId second)
        : Route{ first, second, first }
    {
    }

    ScriptedGame::Step Frame(ScriptedGame& game)
    {
        LoadedLevel& level = game.Level();
        if (!level.IsLoaded())
        {
            Log = &game.GetEngine().Logging().AddSink<CapturedLog>();
            // The halls are cooked for this navigation profile, which a game's own tags name.
            auto& tags = game.GetEngine().World().Entities().GetResource<GameplayTagRegistry>();
            EXPECT_TRUE(tags.RegisterTag("navigation.profile.humanoid").has_value());
            EXPECT_TRUE(level.LoadWorld("test", Route[0]).Succeeded());
            EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 1, .Shapes = 1 })) << "its world scene's";
        }
        const ZoneId zone = Route[Reached];
        if (!HasSettledOn(game, zone, zone == Route[0] ? Route[1] : Route[0]))
            return ScriptedGame::Step::Again;
        EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 2, .Shapes = 2 })) << "stop " << Reached;
        EXPECT_NE(FindZoneNavigation(game.GetEngine().World(), zone), nullptr) << "stop " << Reached;
        if (++Reached < Route.size())
        {
            EXPECT_TRUE(level.FocusZone(Route[Reached]).Succeeded());
            return ScriptedGame::Step::Again;
        }
        Complaints = Log->Errors();
        for (const std::string& warning : Log->Warnings())
            Complaints.push_back(warning);
        return ScriptedGame::Step::Done;
    }

    [[nodiscard]] bool Finished() const { return Reached == Route.size(); }

    // Every error and warning logged on the way.
    std::vector<std::string> Complaints;

private:
    std::vector<ZoneId> Route;
    std::size_t Reached = 0;
    CapturedLog* Log = nullptr;
};
