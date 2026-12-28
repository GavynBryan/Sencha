#include "FpsLevelRun.h"

#include "../support/CapturedLog.h"

#include <app/LoadedLevel.h>
#include <core/logging/LoggingProvider.h>
#include <participant/LocalControl.h>
#include <world/relocation/Relocation.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

// The template's streamed world from its packages, held against the same world from its folder.
#if !defined(TEST_FPS_MODULE_PATH) || !defined(TEST_FPS_PACKAGES)
TEST(FpsPackages, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    constexpr double kFramesPerSecond = 240.0;
    // A minute: far longer than the zones take to load, on a machine that is doing something else.
    constexpr int kFrameLimit = 60 * static_cast<int>(kFramesPerSecond);

    // Puts the player in each of the world's zones in turn, once the one before it is there.
    struct TourProbe
    {
        Engine* Host = nullptr;
        CapturedLog* Log = nullptr;
        std::size_t Visited = 0;
        std::size_t Zones = 0;
        std::vector<std::string> Complaints;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext&)
        {
            if (Log == nullptr)
                Log = &Host->Logging().AddSink<CapturedLog>();
            LoadedLevel& level = Host->Level();
            if (level.IsLoaded() && level.Manifest() != nullptr)
                Tour(level);
            if (++Frames > kFrameLimit || (Zones > 0 && Visited == Zones))
            {
                Complaints = Log->Errors();
                std::ranges::copy(Log->Warnings(), std::back_inserter(Complaints));
                std::ranges::sort(Complaints);
                Host->RequestExit();
            }
        }

        void Tour(LoadedLevel& level)
        {
            World& world = Host->World().Entities();
            const EntityId player = LocalControlSubjectOf(world);
            if (!player.IsValid())
                return;
            const std::vector<ZoneHeader>& zones = level.Manifest()->Zones;
            Zones = zones.size();
            if (Visited < Zones && level.PlayZone() == zones[Visited].Id
                && level.Residency() == LevelResidency::Resident)
                ++Visited;
            // Every frame, so that it does not fall before the zone's floor is there.
            if (Visited < Zones)
            {
                EXPECT_EQ(PlaceEntity(world, player, zones[Visited].Bounds.Center()), PlacementOutcome::Placed);
            }
        }
    };

    TourProbe TourOver(std::vector<std::string> contentRoots, int taskThreads)
    {
        TourProbe seen;
        RunFpsLevel<TourProbe>(LevelReference{ .Kind = LevelKind::World, .Name = "traversal3" }, kFramesPerSecond, [](TourProbe&) {},
                               [&](const TourProbe& probe) { seen = probe; }, -1, [&](EngineRuntimeConfig& config) {
                                   config.ContentRoots = std::move(contentRoots);
                                   config.AsyncTaskThreadCount = taskThreads;
                               });
        return seen;
    }

    class FpsPackages : public ::testing::TestWithParam<int>
    {
    };
    INSTANTIATE_TEST_SUITE_P(Threads, FpsPackages, ::testing::Values(0, 4));
}

TEST_P(FpsPackages, TheWorldStreamsFromThemAsItDoesFromItsFolder)
{
    const TourProbe loose = TourOver({ SENCHA_REPO_ROOT "/templates/fps/assets" }, GetParam());
    ASSERT_GT(loose.Zones, 1u);
    EXPECT_EQ(loose.Visited, loose.Zones);

    const TourProbe packaged = TourOver({ TEST_FPS_PACKAGES "/shared.spak", TEST_FPS_PACKAGES "/client.spak" }, GetParam());
    EXPECT_EQ(packaged.Visited, loose.Zones);
    EXPECT_EQ(packaged.Complaints, loose.Complaints);

    const TourProbe server = TourOver({ TEST_FPS_PACKAGES "/shared.spak" }, GetParam());
    EXPECT_EQ(server.Visited, loose.Zones);
    EXPECT_EQ(server.Complaints, loose.Complaints);
}
#endif
