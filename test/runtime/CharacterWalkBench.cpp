// What a crowd that walks under the world's gravity costs a tick, through the whole movement pipeline and the
// motor. Recorded, not asserted, and it names nothing a character with gravity of its own needs, so it builds and
// runs on a tree from before that too (docs/plans/evidence/spatial-portals/own-up-cost/README.md).

#include "../support/BenchRecorder.h"

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

TEST(CharacterWalkBench, Generate)
{
    const char* out = std::getenv("SENCHA_CHARACTER_WALK_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_CHARACTER_WALK_BENCH_OUT to record the character walk bench";
    constexpr int kCharacters = 1000;
    constexpr int kAcross = 40;
    constexpr int kTicks = 600;

    WorldComponentSchema schema;
    RegisterEngineRuntimeComponents(schema);
    schema.Seal();
    RuntimeWorld runtime(schema);
    World& world = runtime.Entities();
    RegisterMovement(world);
    EngineConfig config;
    RuntimeFrameLoop loop;
    DataAssetCache dataAssets;
    EngineSchedule schedule;
    RegisterPhysics(schedule);
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, dataAssets);
    schedule.Init();
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(500.0f, 0.5f, 500.0f));
    floor.Position = Vec3d(0.0f, -0.5f, 0.0f);
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    (void)schedule.Get<PhysicsStepSystem>()->GetSimulation().AddBody(floor);

    std::vector<EntityId> characters;
    for (int index = 0; index < kCharacters; ++index)
    {
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(3.0f * static_cast<float>(index % kAcross), 0.92f, 3.0f * static_cast<float>(index / kAcross));
        const EntityId character = world.CreateEntity();
        world.AddComponent<LocalTransform>(character, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(character, WorldTransform{ pose });
        world.AddComponent<CharacterController>(character, CharacterController{});
        world.AddComponent<CharacterMovement>(
            character, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
        characters.push_back(character);
    }

    const auto tick = [&](float heading) {
        for (const EntityId character : characters)
            world.TryGet<MovementIntent>(character)->WishDir = Vec3d(std::cos(heading), 0.0f, std::sin(heading));
        const FrameZoneView& zones = runtime.BuildFrameView();
        const FixedSimTime time = loop.GetSimulationClock().BeginFixedTick();
        FixedLogicContext logic{ .Config = config, .Runtime = loop, .Time = time, .Entities = world,
                                 .Partitions = zones.Logic };
        schedule.RunFixedLogic(logic);
        PhysicsContext physics{ config, loop, time, world, zones.Physics, &zones.Logic };
        schedule.RunPhysics(physics);
        runtime.EndFrameView();
        loop.GetSimulationClock().EndFixedTick();
    };
    tick(0.0f); // binds the movers
    std::vector<double> ticks;
    for (int index = 0; index < kTicks; ++index)
    {
        const Bench::Clock::time_point start = Bench::Clock::now();
        tick(0.02f * static_cast<float>(index));
        ticks.push_back(Bench::MillisecondsSince(start));
    }

    // Where they all ended, to the bit, in two parts a recorded number holds in full.
    std::uint32_t ended = 2166136261u;
    for (const EntityId character : characters)
    {
        const Vec3d at = std::as_const(world).TryGet<LocalTransform>(character)->Value.Position;
        for (const float component : { at.X, at.Y, at.Z })
            ended = (ended ^ std::bit_cast<std::uint32_t>(component)) * 16777619u;
    }
    double total = 0.0;
    for (const double milliseconds : ticks)
        total += milliseconds;
    Bench::Recorder recorder;
    recorder.Record("character_walk.total", "ms", total);
    recorder.Record("character_walk.tick_median", "ms", Bench::Median(ticks));
    recorder.Record("character_walk.tick_p95", "ms", Bench::Percentile(ticks, 0.95));
    recorder.Record("character_walk.ended_at_hash_low", "count", ended % 100000u);
    recorder.Record("character_walk.ended_at_hash_high", "count", ended / 100000u);
    EXPECT_TRUE(recorder.WriteJson(out));
    schedule.Shutdown();
}
