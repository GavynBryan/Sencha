// Wind and turbulence: the air a particle moves through (docs/particles/runtime.md,
// "Wind and turbulence").

#include "ParticleTestContent.h"

#include <jobs/JobSystem.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
std::vector<Vec3d> Positions(const ParticleTestContent& content)
{
    std::vector<Vec3d> out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        out.emplace_back(columns.PositionX[index], columns.PositionY[index], columns.PositionZ[index]);
    });
    return out;
}

std::vector<Vec3d> AfterSteps(std::string_view effect, int steps, double seconds, const ParticleEnvironment& air)
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://air.sdata", effect));
    for (int step = 0; step < steps; ++step)
        content.Runtime.Update(content.Effects, seconds / steps, air);
    return Positions(content);
}
} // namespace

TEST(ParticleAir, WindCarriesAParticleThroughItsDragTheSameOverAnyPartitionOfTime)
{
    const std::string drifting =
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [10, 10], "drag": 2, "wind": 1 } ] })";
    const ParticleEnvironment air{ .Wind = Vec3d(3.0f, 0.0f, 0.0f) };
    const std::vector<Vec3d> one = AfterSteps(drifting, 1, 1.0, air);
    const std::vector<Vec3d> many = AfterSteps(drifting, 50, 1.0, air);
    ASSERT_EQ(one.size(), 1u);
    ASSERT_EQ(many.size(), 1u);
    // x(t) = w (t - (1 - e^{-kt}) / k) for a particle starting still.
    const float expected = 3.0f * (1.0f - (1.0f - std::exp(-2.0f)) / 2.0f);
    EXPECT_NEAR(one[0].X, expected, 1.0e-4f);
    EXPECT_NEAR(many[0].X, one[0].X, 1.0e-4f);

    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://air.sdata", drifting));
    content.Runtime.Update(content.Effects, 1.0, air);
    content.Runtime.Update(content.Effects, 1.0, air);
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    float speed = 0.0f;
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) { speed = columns.VelocityX[index]; });
    EXPECT_NEAR(speed, 3.0f * (1.0f - std::exp(-4.0f)), 1.0e-4f) << "drag pulls it to the wind's speed";
}

TEST(ParticleAir, AnEmitterThatDoesNotAskForWindIsNotCarried)
{
    const ParticleEnvironment air{ .Wind = Vec3d(3.0f, 0.0f, 0.0f) };
    const std::vector<Vec3d> still = AfterSteps(
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [10, 10], "drag": 2 } ] })", 10, 1.0, air);
    ASSERT_EQ(still.size(), 1u);
    EXPECT_EQ(still[0], Vec3d::Zero());
}

TEST(ParticleAir, TurbulenceWandersWithinItsStrengthTheSameAtAnyFrameRate)
{
    const std::string wandering = R"({ "emitters": [ { "bursts": [ { "count": 16 } ], "lifetime": [10, 10],
        "turbulence": 0.5, "turbulence_frequency": 3 } ] })";
    const std::vector<Vec3d> one = AfterSteps(wandering, 1, 0.8, {});
    const std::vector<Vec3d> many = AfterSteps(wandering, 48, 0.8, {});
    const std::vector<Vec3d> uneven = AfterSteps(wandering, 7, 0.8, {});
    ASSERT_EQ(one.size(), 16u);
    ASSERT_EQ(many.size(), 16u);
    ASSERT_EQ(uneven.size(), 16u);
    float largest = 0.0f;
    for (std::size_t particle = 0; particle < one.size(); ++particle)
    {
        EXPECT_NEAR(many[particle].X, one[particle].X, 1.0e-5f);
        EXPECT_NEAR(uneven[particle].Z, one[particle].Z, 1.0e-5f);
        for (std::size_t axis = 0; axis < 3; ++axis)
            EXPECT_LE(std::abs(one[particle][axis]), 2.0f * 0.5f) << "no farther than twice its strength on an axis";
        largest = std::max(largest, one[particle].Magnitude());
    }
    EXPECT_GT(largest, 0.05f) << "it wandered";
    EXPECT_NE(one[0], one[1]) << "each particle wanders its own way";
}

TEST(ParticleAir, WindNeedsADragToCarryAParticle)
{
    ParticleEffect effect;
    std::vector<AssetRef> dependencies;
    std::string error;
    const std::optional<JsonValue> data =
        JsonParse(R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "wind": 1 } ] })");
    ASSERT_TRUE(data.has_value());
    EXPECT_FALSE(CompileParticleEffect(*data, effect, dependencies, error));
    EXPECT_NE(error.find("$.data.emitters[0].wind"), std::string::npos) << error;
    EXPECT_NE(error.find("drag"), std::string::npos) << error;
}

namespace
{
// Every column of every living particle, emitter by emitter, and each emitter's bounds.
struct ParticleStateBytes
{
    std::vector<float> Floats;
    std::vector<std::uint32_t> Words;
    std::size_t Wanderers = 0;
};

ParticleStateBytes StateOf(const ParticleTestContent& content)
{
    ParticleStateBytes out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        const Aabb3d bounds = view.State.Bounds;
        out.Floats.insert(out.Floats.end(), { bounds.Min.X, bounds.Min.Y, bounds.Min.Z, bounds.Max.X, bounds.Max.Y,
                                              bounds.Max.Z });
        out.Words.push_back(view.State.Count);
        if (view.Definition.Turbulence > 0.0f)
            out.Wanderers += view.State.Count;
        content.Runtime.ForEachRun(view.State, [&](std::size_t first, std::uint32_t count) {
            for (std::size_t p = first; p < first + count; ++p)
            {
                out.Floats.insert(out.Floats.end(), { columns.PositionX[p], columns.PositionY[p], columns.PositionZ[p],
                                                      columns.VelocityX[p], columns.VelocityY[p], columns.VelocityZ[p],
                                                      columns.Age[p], columns.InverseLifetime[p], columns.RestAge[p] });
                out.Words.push_back(columns.Seed[p]);
                out.Words.push_back(columns.StartsStrip[p]);
            }
        });
    });
    return out;
}

ParticleStateBytes PlayedWith(JobSystem* jobs)
{
    ParticleTestContent content({ .Particles = 98304, .BlockSize = 32, .Effects = 16, .SpawnRequests = 16 });
    const std::string wander = R"("max_particles": 9000, "rate": 4000, "duration": 1000, "lifetime": [1.5, 2.5],
        "shape": "cone", "angle": 40, "speed": [1, 4], "drag": 0.4, "gravity": 0.3, "wind": 1,
        "turbulence": 0.5, "turbulence_frequency": 2)";
    const DataAssetHandle smoke = content.Add("asset://smoke.sdata", R"({ "emitters": [
        { )" + wander + R"( }, { )" + wander + R"(, "render": "ribbon" },
        { "max_particles": 9000, "rate": 4000, "duration": 1000, "lifetime": [1, 2], "speed": [1, 3] } ] })");
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = Vec3d(-3.0f, 0.0f, 0.0f), .Seed = 11 });
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = Vec3d(3.0f, 0.0f, 0.0f), .Seed = 12 });
    const ParticleEffectHandle carried = content.Hold(smoke, Vec3d(0.0f, 2.0f, 0.0f), 13, ParticleSimulationSpace::Local);
    for (int frame = 0; frame < 150; ++frame)
    {
        content.Runtime.Admit(content.Effects);
        const float angle = 0.02f * static_cast<float>(frame);
        content.Runtime.Place(carried, ParticleTestContent::FrameAt(Vec3d(angle, 2.0f, 0.0f),
                                                                    Quatf::FromAxisAngle(Vec3d::Up(), angle)),
                              0);
        // A frame time that is not a whole step keeps the clamp and the carries honest.
        content.Runtime.Advance(content.Effects, 1.0 / 60.0 + 0.0013 * (frame % 3),
                                { .Wind = Vec3d(1.0f, 0.0f, 0.5f), .Jobs = jobs });
    }
    return StateOf(content);
}
} // namespace

// Wandering particles moved across any number of workers end every column and
// every emitter's bounds exactly where the serial step puts them.
TEST(ParticleAir, WanderingParticlesMovedAcrossWorkersMatchTheSerialStep)
{
    const ParticleStateBytes serial = PlayedWith(nullptr);
    ASSERT_GE(serial.Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to move across workers";
    for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
    {
        JobSystem jobs(workers);
        const ParticleStateBytes parallel = PlayedWith(&jobs);
        ASSERT_EQ(parallel.Floats.size(), serial.Floats.size()) << workers << " workers";
        ASSERT_EQ(parallel.Words, serial.Words) << workers << " workers";
        EXPECT_EQ(std::memcmp(parallel.Floats.data(), serial.Floats.data(), serial.Floats.size() * sizeof(float)), 0)
            << workers << " workers";
    }
}
