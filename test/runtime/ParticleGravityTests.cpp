// Particles fall by the world's gravity, their emitter's scale kept apart from its
// acceleration (docs/particles/runtime.md, "Motion").

#include "ParticleTestContent.h"

#include <app/GameContexts.h>
#include <camera/PresentedFrame.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/WorldGravity.h>

#include <gtest/gtest.h>

#include <memory>

namespace
{
constexpr std::string_view kBlown = R"({ "emitters": [
    { "max_particles": 2000, "rate": 600, "duration": 1000, "lifetime": [0.5, 2], "shape": "cone", "angle": 40,
      "speed": [1, 6], "gravity": 0.3, "acceleration": [0.7, 1.3, -0.4], "drag": 0.6, "wind": 1 },
    { "max_particles": 2000, "rate": 400, "duration": 1000, "lifetime": [0.5, 1.5], "speed": [0, 3], "gravity": -0.05,
      "drag": 1.7, "wind": 0.4, "turbulence": 0.5, "turbulence_frequency": 2 },
    { "max_particles": 2000, "rate": 400, "duration": 1000, "lifetime": [1, 1], "speed": [2, 3], "gravity": 1,
      "render": "ribbon" } ] })";

// Gravity as the loader once baked it: summed into the acceleration of an emitter
// with no scale left.
std::shared_ptr<ParticleEffect> WithGravityBaked(ParticleEffect effect)
{
    for (ParticleEmitterDefinition& emitter : effect.Emitters)
    {
        emitter.Acceleration += Vec3d(0.0f, -WorldGravity{}.Strength * emitter.GravityScale, 0.0f);
        emitter.GravityScale = 0.0f;
    }
    return std::make_shared<ParticleEffect>(std::move(effect));
}

ParticleStateBytes Played(std::shared_ptr<ParticleEffect> effect, ParticleSimulationSpace space)
{
    ParticleTestContent content;
    const DataAssetHandle asset =
        content.Effects.Register("asset://blown.sdata", std::string(kParticleEffectType), std::move(effect));
    const ParticleEffectHandle held = content.Hold(asset, Vec3d(1.0f, 2.0f, 3.0f), 7, space);
    for (int frame = 0; frame < 120; ++frame)
    {
        const float angle = 0.03f * static_cast<float>(frame);
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(held,
                              ParticleTestContent::FrameAt(Vec3d(angle, 2.0f, 0.0f),
                                                           Quatf::FromAxisAngle(Vec3d::Right(), angle)),
                              0);
        content.Runtime.Advance(content.Effects, 1.0 / 60.0 + 0.0013 * (frame % 3),
                                { .Wind = Vec3d(1.5f, 0.25f, -0.5f) });
    }
    return content.StateBytes();
}
} // namespace

TEST(ParticleGravity, KeptApartItMovesParticlesAsTheBakedSumDidBitForBit)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(kBlown);
    const std::shared_ptr<ParticleEffect> baked = WithGravityBaked(*effect);
    for (const ParticleSimulationSpace space : { ParticleSimulationSpace::World, ParticleSimulationSpace::Local })
    {
        const ParticleStateBytes apart = Played(effect, space);
        EXPECT_GT(apart.Words.size(), 1000u) << "enough particles to mean something";
        EXPECT_TRUE(apart.BitwiseEqual(Played(baked, space)));
    }

    const Vec3d wind(1.5f, 0.25f, -0.5f);
    for (std::size_t emitter = 0; emitter < effect->Emitters.size(); ++emitter)
    {
        const ParticleEmitterDefinition& kept = effect->Emitters[emitter];
        const ParticleEmitterDefinition& summed = baked->Emitters[emitter];
        EXPECT_EQ(ParticleTravelBound(kept, Gravity{}, wind), ParticleTravelBound(summed, Gravity{}, wind));
        EXPECT_EQ(ParticleStepReach(kept, 4.0f, Gravity{}, wind, 0.016f),
                  ParticleStepReach(summed, 4.0f, Gravity{}, wind, 0.016f));
    }
}

TEST(ParticleGravity, TheSystemDropsParticlesByTheirWorldsStrength)
{
    const auto heightAfterASecond = [](float strength) {
        ParticleTestContent content;
        World world;
        world.SetResource(WorldGravity{ .Strength = strength });
        ParticleRuntime& runtime = world.AddResource<ParticleRuntime>(ParticleLimits{});
        const DataAssetHandle drop = content.Add("asset://drop.sdata", R"({ "emitters": [
            { "bursts": [ { "count": 1 } ], "lifetime": [10, 10], "gravity": 0.5 } ] })");
        ParticleSystem system(content.Effects, nullptr, nullptr);
        system.Settings.MaxStepSeconds = 1.0f;
        EngineConfig config;
        RuntimeFrameLoop loop;
        const PresentedFrame frame;
        StoragePartitionSet partitions;
        partitions.Add(StoragePartitionId::Default());
        EXPECT_TRUE(runtime.Enqueue({ .Effect = drop, .Seed = 1 }));
        for (const double seconds : { 0.0, 0.5, 1.0 })
        {
            PresentationUpdateContext ctx{ .Config = config, .Runtime = loop,
                                           .Presentation = { .SimulationSeconds = seconds }, .Frame = frame,
                                           .Entities = world, .Partitions = partitions };
            system.PresentationUpdate(ctx);
        }
        EXPECT_EQ(runtime.LiveParticles(), 1u);
        float height = 0.0f;
        runtime.ForEachEmitter([&](const ParticleEmitterView& view) { height = view.State.Bounds.Min.Y; });
        return height;
    };
    EXPECT_NEAR(heightAfterASecond(WorldGravity{}.Strength), -0.25f * WorldGravity{}.Strength, 1.0e-4f);
    EXPECT_NEAR(heightAfterASecond(3.0f), -0.25f * 3.0f, 1.0e-4f);
    EXPECT_EQ(heightAfterASecond(0.0f), 0.0f);
}
