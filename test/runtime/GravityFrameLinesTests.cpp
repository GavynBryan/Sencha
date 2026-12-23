// gravity.debug.draw: which way is up for whoever's gravity is not the World's.

#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <debug/DebugLines.h>
#include <debug/GravityFrameLines.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputFrame.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

TEST(GravityFrameLines, OnlyWhoeverFallsAnotherWayIsDrawnAndOnlyWhileAsked)
{
    World world;
    ComponentRegistrar registrar(world);
    RegisterEngineComponents(registrar);
    ConsoleRegistry console;
    GravityFrameLinesSystem system(console);
    for (const Quatf& frame : { Quatf::Identity(), Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)) })
    {
        const EntityId entity = world.CreateEntity();
        world.AddComponent<GravityFrame>(entity, GravityFrame{});
        world.AddComponent<WorldTransform>(
            entity, WorldTransform{ Transform3f{ Vec3d(2.0f, 1.0f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        ASSERT_TRUE(SetGravityFrame(world, entity, frame, { "test" }));
    }
    EngineConfig config;
    RuntimeFrameLoop loop;
    InputFrame input;
    const StoragePartitionSet partitions;
    FrameUpdateContext frame{ .Config = config, .Runtime = loop, .Input = input, .Presentation = {},
                              .Entities = world, .Partitions = partitions };
    system.FrameUpdate(frame);
    EXPECT_FALSE(world.HasResource<DebugLineChannels>());

    console.FindCVar("gravity.debug.draw")->CurrentValue = true;
    system.FrameUpdate(frame);
    DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
    const DebugLineList& drawn = channels.Lines(channels.Channel("gravity"));
    ASSERT_EQ(drawn.OnTop().size(), 4u) << "one line up and the three strokes of its cross";
    EXPECT_EQ(drawn.OnTop()[0].From, Vec3d(2.0f, 1.0f, 0.0f));
    EXPECT_EQ(drawn.OnTop()[0].To, Vec3d(3.5f, 1.0f, 0.0f));

    console.FindCVar("gravity.debug.draw")->CurrentValue = false;
    system.FrameUpdate(frame);
    EXPECT_TRUE(drawn.Empty());
}
