#include "../physics/LinkCrossingHost.h"
#include "LinkedViewTestScene.h"

#include <app/DefaultRenderPipeline.h>
#include <app/EngineConsoleBuiltins.h>
#include <core/console/ConsoleRegistry.h>
#include <profiling/RenderInstrumentation.h>
#include <profiling/RenderStats.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

// The cvar's path to the selection: docs/renderer/linked-lights.md, "Limits".
namespace
{
using namespace LinkCrossingTest;
using LinkedViewTestScene::Eye;

struct LitDoorFrame
{
    ConsoleRegistry Console;
    RuntimeFrameLoop Loop;
    EngineRuntimeConfig Runtime;
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets;
    DoorWorld Doors{ Around::Open };
    RenderStats Stats;
    RenderInstrumentation Instrumentation{ .Stats = &Stats };
    DefaultRenderPipeline Pipeline{ &Logging, &Console };

    LitDoorFrame(std::uint32_t lights, bool doorCarriesLiveLight = true)
    {
        EngineConsoleBuiltins::RegisterRuntimeCVars(Console, Loop, Runtime);
        Pipeline.SetAssetStores(Meshes, Materials, MaterialSets);
        Pipeline.SetInstrumentation(&Instrumentation);
        if (doorCarriesLiveLight)
        {
            WorldLink door = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            door.CarriesLiveLight = true;
            Doors.DestroyLinks();
            Doors.AuthorLink(door);
            Doors.Resolve();
        }
        World& world = Doors.Runtime.Entities();
        const ResolvedLink& door = *world.GetResource<ResolvedLinks>().Find(kDoor);
        for (std::uint32_t light = 0; light < lights; ++light)
        {
            const EntityId entity = world.CreateEntity(Doors.PartitionOf(kRoom));
            WorldTransform at{};
            at.Value.Position = door.FrameA.Origin + door.FrameA.Normal * 3.0f;
            world.AddComponent(entity, at);
            world.AddComponent(entity, PointLightComponent{});
        }
        Pipeline.GetCameraData() = Eye(Vec3d{ 36.0f, 1.5f, 0.0f }, -90.0f);
    }

    void SetMaxLightImages(double value)
    {
        ASSERT_TRUE(Console.SetCVar("render.light_images.max", value, { "test" }, ConsolePhase::EngineReady).Succeeded());
    }

    void Extract()
    {
        Pipeline.ExtractLinkedViews(Doors.Runtime.Entities(), Doors.Partitions, 1.0, RenderExtent{ 1280, 720 });
    }
};
} // namespace

TEST(LightImageCVar, ADefaultCVarDrawsEveryImageOfAFewLights)
{
    LitDoorFrame frame(2);
    frame.Extract();
    EXPECT_EQ(frame.Stats.LightImageCandidates, 2u);
    EXPECT_EQ(frame.Stats.LightImagesPacked, 2u);
    EXPECT_EQ(frame.Stats.LightImagesDropped, 0u);
}

TEST(LightImageCVar, TheCVarSetsHowManyImagesTheSelectionKeeps)
{
    LitDoorFrame frame(2);
    frame.SetMaxLightImages(1.0);
    frame.Extract();
    EXPECT_EQ(frame.Stats.LightImagesPacked, 1u);
    EXPECT_EQ(frame.Stats.LightImagesDropped, 1u);
}

TEST(LightImageCVar, ZeroCarriesNoLightAndCountsNoDrop)
{
    LitDoorFrame frame(2);
    frame.SetMaxLightImages(0.0);
    frame.Extract();
    EXPECT_EQ(frame.Stats.LightImageCandidates, 0u);
    EXPECT_EQ(frame.Stats.LightImagesPacked, 0u);
    EXPECT_EQ(frame.Stats.LightImagesDropped, 0u);
}

TEST(LightImageCVar, ADoorAuthoredWithoutLiveLightCarriesNone)
{
    LitDoorFrame frame(2, false);
    ASSERT_FALSE(frame.Doors.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->CarriesLiveLight);
    frame.Extract();
    EXPECT_EQ(frame.Stats.LightImageCandidates, 0u);
    EXPECT_EQ(frame.Stats.LightImagesPacked, 0u);
    EXPECT_EQ(frame.Stats.LightImagesDropped, 0u);
}
