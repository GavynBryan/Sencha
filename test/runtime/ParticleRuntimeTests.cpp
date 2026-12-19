// The particle runtime as a pure function of elapsed time: what spawns when,
// how it moves and expires, how storage stays dense, what every limit refuses,
// and how an effect ends, restarts on reload and frees what it held.

#include "ParticleTestContent.h"

#include <particles/ParticleMotion.h>
#include <particles/ParticleSampling.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <vector>

namespace
{
constexpr const char* kBurst = R"({ "emitters": [ { "max_particles": 64, "bursts": [ { "count": 10 } ],
    "lifetime": [1, 1], "speed": [0, 0] } ] })";

std::uint32_t HeldBlocksOfChains(const ParticleTestContent& content)
{
    std::uint32_t blocks = 0;
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        content.Runtime.ForEachRun(view.State, [&](std::size_t, std::uint32_t) { ++blocks; });
    });
    return blocks;
}

// Each emitter's chain holds exactly the blocks its count needs, full but for
// the last, and the pool holds nothing else.
void ExpectDense(const ParticleTestContent& content)
{
    const std::uint32_t blockSize = content.Runtime.Blocks().BlockSize();
    std::uint32_t live = 0;
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        std::uint32_t runs = 0;
        std::uint32_t total = 0;
        content.Runtime.ForEachRun(view.State, [&](std::size_t first, std::uint32_t count) {
            EXPECT_EQ(first % blockSize, 0u);
            EXPECT_TRUE(count == blockSize || total + count == view.State.Count) << "only the last block is partial";
            total += count;
            ++runs;
        });
        EXPECT_EQ(total, view.State.Count);
        EXPECT_EQ(runs, (view.State.Count + blockSize - 1) / blockSize);
        live += view.State.Count;
    });
    EXPECT_EQ(live, content.Runtime.LiveParticles());
    EXPECT_EQ(HeldBlocksOfChains(content), content.Runtime.Blocks().HeldBlocks());
}

std::vector<float> SortedAges(const ParticleTestContent& content)
{
    std::vector<float> ages;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) { ages.push_back(columns.Age[index]); });
    std::sort(ages.begin(), ages.end());
    return ages;
}
} // namespace

TEST(ParticleRuntime, ABurstLivesItsLifetimeAndTheEffectEndsWithIt)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Emit(content.Add("asset://fx/burst.sdata", kBurst));
    ASSERT_TRUE(content.Runtime.Contains(effect));
    EXPECT_EQ(content.Runtime.LiveParticles(), 10u) << "a burst at time zero shows on the frame it starts";
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 10u);

    content.Advance(0.05);
    for (int frame = 0; frame < 18; ++frame)
        content.Advance(0.05);
    EXPECT_EQ(content.Runtime.LiveParticles(), 10u) << "0.95 s into a 1 s life";
    content.Advance(0.05);
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
    EXPECT_EQ(content.Runtime.LastUpdate().Expired, 10u);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsRetired, 1u);
    EXPECT_FALSE(content.Runtime.Contains(effect)) << "a finished transient effect reclaims itself";
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
    EXPECT_EQ(content.Runtime.ResidentEffects(), 0u) << "and releases its effect's lease";
}

TEST(ParticleRuntime, SwapRemovalKeepsExactlyTheLivingAcrossAdjacentAndLastExpiries)
{
    for (const std::uint32_t blockSize : { 1u, 2u, 3u, 8u, 64u })
    {
        ParticleTestContent content({ .Particles = 512, .BlockSize = blockSize });
        constexpr const char* kMixed = R"({ "emitters": [ {
            "max_particles": 200, "bursts": [ { "count": 200 } ], "lifetime": [0.05, 1.0] } ] })";
        const ParticleEffectHandle effect = content.Emit(content.Add("asset://fx/mixed.sdata", kMixed), Vec3d::Zero(), 99);
        ASSERT_TRUE(content.Runtime.Contains(effect));
        const std::shared_ptr<ParticleEffect> definition = ParticleTestContent::Compile(kMixed);
        std::vector<float> lifetimes;
        for (std::uint32_t serial = 0; serial < 200; ++serial)
            lifetimes.push_back(
                SampleParticleSpawn(definition->Emitters[0], Vec3d::Up(), ParticleSeed(99, 0, serial)).Lifetime);

        double elapsed = 0.0;
        for (const double step : { 0.03, 0.07, 0.11, 0.2, 0.13, 0.2, 0.3 })
        {
            content.Advance(step);
            elapsed += step;
            std::multiset<std::uint32_t> expected;
            for (std::uint32_t serial = 0; serial < 200; ++serial)
                if (static_cast<float>(elapsed) * (1.0f / lifetimes[serial]) < 1.0f - 1e-4f)
                    expected.insert(ParticleSeed(99, 0, serial));
            std::multiset<std::uint32_t> seen;
            const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
            content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
                seen.insert(columns.Seed[index]);
                EXPECT_LT(columns.Age[index] * columns.InverseLifetime[index], 1.0f);
            });
            if (seen.size() != expected.size())
                EXPECT_LE(std::max(seen.size(), expected.size()) - std::min(seen.size(), expected.size()), 1u)
                    << "only a particle within float rounding of its end may differ";
            else
                EXPECT_EQ(seen, expected) << "block size " << blockSize << " at " << elapsed << " s";
            ExpectDense(content);
        }
    }
}

TEST(ParticleRuntime, AnExpiredParticleIsReplacedByTheLastAndTheLastIsTestedInItsPlace)
{
    ParticleTestContent content({ .Particles = 16, .BlockSize = 2 });
    // Three particles at 0 and three at 0.5, all living one second: at 1 s the
    // first three expire side by side, each filled by a younger one from the end.
    const ParticleEffectHandle effect = content.Emit(content.Add("asset://fx/two.sdata", R"({ "emitters": [ {
        "max_particles": 16, "bursts": [ { "time": 0, "count": 3 }, { "time": 0.5, "count": 3 } ],
        "lifetime": [1, 1] } ] })"));
    content.Advance(0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 6u);
    ExpectDense(content);
    content.Advance(0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 3u);
    EXPECT_EQ(content.Runtime.LastUpdate().Expired, 3u);
    for (const float age : SortedAges(content))
        EXPECT_FLOAT_EQ(age, 0.5f) << "only the younger burst is left";
    ExpectDense(content);
    content.Advance(0.5);
    EXPECT_FALSE(content.Runtime.Contains(effect));
    ExpectDense(content);
}

TEST(ParticleRuntime, RateEmissionIsTheSameOverAnyPartitionOfTime)
{
    constexpr const char* kRate = R"({ "emitters": [ { "max_particles": 1000, "rate": 37.5, "duration": 1,
        "lifetime": [5, 5], "speed": [1, 3], "drag": 1.5, "gravity": 1 } ] })";
    const std::vector<std::vector<double>> partitions = {
        std::vector<double>(60, 1.0 / 60.0),
        std::vector<double>(144, 1.0 / 144.0),
        { 0.1, 0.1, 0.1, 0.1, 0.1, 0.1, 0.1, 0.1, 0.1, 0.1 },
        { 0.013, 0.087, 0.05, 0.25, 0.1, 0.0, 0.2, 0.1, 0.2 },
    };
    std::vector<std::vector<float>> agesPerPartition;
    std::vector<std::vector<float>> heightsPerPartition;
    for (const std::vector<double>& partition : partitions)
    {
        ParticleTestContent content;
        content.Runtime.Settings.MaxStepSeconds = 1.0f;
        (void)content.Emit(content.Add("asset://fx/rate.sdata", kRate), Vec3d::Zero(), 5);
        double elapsed = 0.0;
        for (const double step : partition)
        {
            content.Advance(step);
            elapsed += step;
        }
        ASSERT_NEAR(elapsed, 1.0, 1e-9);
        EXPECT_EQ(content.Runtime.LiveParticles(), 37u) << "a fractional rate owes the same count";
        agesPerPartition.push_back(SortedAges(content));
        std::vector<float> heights;
        const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
        content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
            heights.push_back(columns.PositionY[index]);
        });
        std::sort(heights.begin(), heights.end());
        heightsPerPartition.push_back(heights);
    }
    for (std::size_t partition = 1; partition < partitions.size(); ++partition)
    {
        ASSERT_EQ(agesPerPartition[partition].size(), agesPerPartition[0].size());
        for (std::size_t i = 0; i < agesPerPartition[0].size(); ++i)
        {
            EXPECT_NEAR(agesPerPartition[partition][i], agesPerPartition[0][i], 1e-4f)
                << "spawned within a step, aged by the rest of it: no pulse at frame boundaries";
            EXPECT_NEAR(heightsPerPartition[partition][i], heightsPerPartition[0][i], 1e-3f);
        }
    }
    const std::vector<float>& ages = agesPerPartition[0];
    for (std::size_t i = 0; i + 1 < ages.size(); ++i)
        EXPECT_NEAR(ages[i + 1] - ages[i], 1.0f / 37.5f, 1e-4f) << "evenly spaced in time";
}

TEST(ParticleRuntime, BurstsFireOnceEachAsTheirTimeIsReached)
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/bursts.sdata", R"({ "emitters": [ { "max_particles": 64,
        "bursts": [ { "time": 0, "count": 1 }, { "time": 0.25, "count": 2 }, { "time": 0.5, "count": 4 } ],
        "lifetime": [10, 10] } ] })"));
    EXPECT_EQ(content.Runtime.LiveParticles(), 1u);
    content.Advance(0.2);
    EXPECT_EQ(content.Runtime.LiveParticles(), 1u);
    content.Advance(0.05);
    EXPECT_EQ(content.Runtime.LiveParticles(), 3u) << "a burst exactly at a step's end fires in that step";
    content.Advance(0.0);
    EXPECT_EQ(content.Runtime.LiveParticles(), 3u) << "and not again";
    content.Advance(0.3);
    EXPECT_EQ(content.Runtime.LiveParticles(), 7u);
    std::vector<float> ages = SortedAges(content);
    EXPECT_NEAR(ages.front(), 0.05f, 1e-5f) << "spawned at 0.5 and aged by the 0.05 after it";
}

TEST(ParticleRuntime, TimePastTheClampIsDroppedForMotionAgingAndEmission)
{
    ParticleTestContent content;
    content.Runtime.Settings.MaxStepSeconds = 0.1f;
    (void)content.Emit(content.Add("asset://fx/clamp.sdata", R"({ "emitters": [
        { "max_particles": 64, "bursts": [ { "count": 1 } ], "lifetime": [10, 10], "speed": [2, 2],
          "shape": "cone", "angle": 0 },
        { "max_particles": 64, "rate": 10, "duration": 10, "lifetime": [10, 10] } ] })"));
    content.Advance(0.5);
    EXPECT_FLOAT_EQ(content.Runtime.LastUpdate().SteppedSeconds, 0.1f);
    EXPECT_FLOAT_EQ(content.Runtime.LastUpdate().DroppedSeconds, 0.4f);
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    std::vector<float> heights;
    content.ForEachParticle([&](const ParticleEmitterView& view, std::size_t index) {
        EXPECT_LE(columns.Age[index], 0.1f + 1e-6f) << "aged by the clamped step";
        if (view.Emitter == 0)
            heights.push_back(columns.PositionY[index]);
    });
    ASSERT_EQ(heights.size(), 1u);
    EXPECT_NEAR(heights[0], 0.2f, 1e-5f) << "moved by the clamped step at 2 m/s";
    EXPECT_EQ(content.Runtime.LiveParticles(), 2u) << "the rate owed one particle for 0.1 s, not five for 0.5 s";
}

TEST(ParticleRuntime, ExactMotionLandsTheSameWhateverTheStepSize)
{
    const auto land = [](float drag, float seconds, int steps) {
        Vec3d position = Vec3d::Zero();
        Vec3d velocity(3.0f, 5.0f, -1.0f);
        const Vec3d a(0.5f, -9.81f, 0.0f);
        const ParticleMotionStep motion = ParticleMotionOver(drag, seconds / static_cast<float>(steps));
        for (int step = 0; step < steps; ++step)
        {
            position += velocity * motion.VelocityGain + a * motion.AccelerationGain;
            velocity = velocity * motion.Decay + a * motion.VelocityGain;
        }
        return std::pair{ position, velocity };
    };
    for (const float drag : { 0.0f, 1.0e-4f, 0.5f, 3.0f, 40.0f })
    {
        const auto [once, onceVelocity] = land(drag, 1.0f, 1);
        for (const int steps : { 2, 7, 60, 240 })
        {
            const auto [many, manyVelocity] = land(drag, 1.0f, steps);
            EXPECT_NEAR(many.X, once.X, 2e-4f) << "drag " << drag << " in " << steps;
            EXPECT_NEAR(many.Y, once.Y, 2e-4f) << "drag " << drag << " in " << steps;
            EXPECT_NEAR(manyVelocity.Y, onceVelocity.Y, 2e-4f) << "drag " << drag << " in " << steps;
        }
    }
    const auto [free, freeVelocity] = land(0.0f, 2.0f, 1);
    EXPECT_NEAR(free.Y, 5.0f * 2.0f - 0.5f * 9.81f * 4.0f, 1e-4f) << "no drag is the ballistic arc";
    const auto [held, heldVelocity] = land(3.0f, 50.0f, 1);
    EXPECT_NEAR(heldVelocity.Y, -9.81f / 3.0f, 1e-4f) << "drag settles at terminal velocity";
}

TEST(ParticleRuntime, EveryLimitRefusesAndCountsWithoutDisturbingWhatItHolds)
{
    ParticleTestContent content({ .Particles = 8, .BlockSize = 4, .Effects = 2, .SpawnRequests = 3 });
    const DataAssetHandle capped = content.Add("asset://fx/capped.sdata", R"({ "emitters": [ { "max_particles": 3,
        "bursts": [ { "count": 5 } ], "lifetime": [1, 1] } ] })");
    const DataAssetHandle big = content.Add("asset://fx/big.sdata", R"({ "emitters": [ { "max_particles": 20,
        "bursts": [ { "count": 20 } ], "lifetime": [1, 1] } ] })");

    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = DataAssetHandle{ 77, 3 } }));
    content.Advance(0.0);
    EXPECT_EQ(content.Runtime.LastUpdate().UnresolvedEffects, 1u) << "a request naming nothing resident starts nothing";
    EXPECT_EQ(content.Runtime.ActiveEffects(), 0u);

    (void)content.Emit(capped);
    EXPECT_EQ(content.Runtime.LiveParticles(), 3u);
    EXPECT_EQ(content.Runtime.LastUpdate().Capped, 2u) << "an emitter's own most is authored, not overload";
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedParticles, 0u);

    (void)content.Emit(big);
    EXPECT_EQ(content.Runtime.LiveParticles(), 7u) << "the pool's last block, four particles";
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedParticles, 16u);
    EXPECT_EQ(content.Runtime.Blocks().FreeBlocks(), 0u);
    ExpectDense(content);

    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = capped }));
    content.Advance(0.0);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedEffects, 1u) << "two effects is the limit";
    EXPECT_EQ(content.Runtime.ActiveEffects(), 2u);

    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = big }));
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = big }));
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = big }));
    EXPECT_FALSE(content.Runtime.Enqueue({ .Effect = big })) << "three requests a frame";
    content.Advance(0.0);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedRequests, 1u);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedEffects, 3u);
    EXPECT_EQ(content.Runtime.PendingRequests(), 0u);
    EXPECT_EQ(content.Runtime.LiveParticles(), 7u) << "what it holds is untouched";
    ExpectDense(content);

    content.Advance(1.0);
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
    EXPECT_EQ(content.Runtime.ActiveEffects(), 0u);
    (void)content.Emit(big);
    EXPECT_EQ(content.Runtime.LiveParticles(), 8u) << "freed capacity serves the next spawn";
}

TEST(ParticleRuntime, AStaleHandleFindsNothingAndDestroysNothing)
{
    ParticleTestContent content;
    const DataAssetHandle asset = content.Add("asset://fx/burst.sdata", kBurst);
    const ParticleEffectHandle first = content.Emit(asset);
    ASSERT_TRUE(first.IsValid());
    EXPECT_TRUE(content.Runtime.Destroy(first));
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
    EXPECT_FALSE(content.Runtime.Contains(first));
    EXPECT_FALSE(content.Runtime.Destroy(first));
    const ParticleEffectHandle second = content.Emit(asset);
    EXPECT_EQ(second.Index, first.Index) << "the slot is reused";
    EXPECT_NE(second, first);
    EXPECT_FALSE(content.Runtime.Contains(first)) << "and the old handle does not reach its new tenant";
    EXPECT_TRUE(content.Runtime.Contains(second));
}

TEST(ParticleRuntime, StartingAndEndingEffectsRepeatedlyHoldsNoMoreThanItsPeak)
{
    ParticleTestContent content({ .Particles = 256, .BlockSize = 16, .Effects = 8, .SpawnRequests = 8 });
    const DataAssetHandle asset = content.Add("asset://fx/burst.sdata", kBurst);
    std::uint32_t widestSlot = 0;
    for (int round = 0; round < 500; ++round)
    {
        for (int k = 0; k < 4; ++k)
            EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = asset, .Seed = static_cast<std::uint64_t>(round * 4 + k + 1) }));
        content.Advance(0.0);
        for (const ParticleEffectHandle started : content.Runtime.Started())
            widestSlot = std::max(widestSlot, started.Index);
        if (round % 2 == 0)
            content.Runtime.Clear();
        else
            content.Advance(1.0);
        EXPECT_EQ(content.Runtime.ActiveEffects(), 0u);
        EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
        EXPECT_EQ(content.Runtime.ResidentEffects(), 0u);
    }
    EXPECT_LE(widestSlot, 4u) << "instance slots are reused, not grown";
    EXPECT_EQ(content.Runtime.Blocks().FreeBlocks(), content.Runtime.Blocks().BlockCount());
}

TEST(ParticleRuntime, AReloadedEffectRestartsItsInstancesWithTheNewDefinition)
{
    ParticleTestContent content;
    const DataAssetHandle asset = content.Add("asset://fx/reload.sdata", kBurst);
    const ParticleEffectHandle effect = content.Emit(asset, Vec3d(1.0f, 2.0f, 3.0f), 42);
    content.Advance(0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 10u);

    content.Reload("asset://fx/reload.sdata", R"({ "emitters": [
        { "max_particles": 64, "bursts": [ { "count": 3 } ], "lifetime": [2, 2] },
        { "max_particles": 64, "bursts": [ { "count": 2 } ], "lifetime": [2, 2] } ] })");
    content.Advance(0.1);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsRestarted, 1u);
    ASSERT_TRUE(content.Runtime.Contains(effect)) << "the instance keeps its handle, place and seed";
    EXPECT_EQ(content.Runtime.Find(effect)->EmitterCount, 2u);
    EXPECT_EQ(content.Runtime.Find(effect)->Frame.Origin, Vec3d(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(content.Runtime.LiveParticles(), 5u);
    for (const float age : SortedAges(content))
        EXPECT_NEAR(age, 0.1f, 1e-6f) << "started over at the reload";
    ExpectDense(content);
    content.Advance(0.1);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsRestarted, 0u) << "once per reload";
}

TEST(ParticleRuntime, AnUnseededEmitPicksNewParticlesAndASeededOneRepeats)
{
    ParticleTestContent content;
    const DataAssetHandle asset = content.Add("asset://fx/spray.sdata", R"({ "emitters": [ { "max_particles": 8,
        "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "speed": [1, 5] } ] })");
    const auto seedOf = [&](ParticleEffectHandle handle) { return content.Runtime.Find(handle)->Seed; };
    const ParticleEffectHandle a = content.Emit(asset, Vec3d::Zero(), 7);
    const ParticleEffectHandle b = content.Emit(asset, Vec3d::Zero(), 7);
    const ParticleEffectHandle c = content.Emit(asset, Vec3d::Zero(), 0);
    const ParticleEffectHandle d = content.Emit(asset, Vec3d::Zero(), 0);
    EXPECT_EQ(seedOf(a), seedOf(b));
    EXPECT_NE(seedOf(c), seedOf(d));
    EXPECT_NE(seedOf(c), 0u);
}

TEST(ParticleSampling, ShapesSampleUniformlyAndSeedsRepeat)
{
    const auto emitterOf = [](std::string_view json) { return ParticleTestContent::Compile(json)->Emitters[0]; };
    const ParticleEmitterDefinition point = emitterOf(
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "speed": [1, 1] } ] })");
    const ParticleEmitterDefinition ball = emitterOf(
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "shape": "sphere", "radius": 2 } ] })");
    const ParticleEmitterDefinition cone = emitterOf(R"({ "emitters": [ { "bursts": [ { "count": 1 } ],
        "lifetime": [1, 1], "speed": [1, 1], "shape": "cone", "angle": 40 } ] })");
    const Vec3d axis = Vec3d(0.2f, 0.9f, -0.3f).Normalized();
    constexpr int kSamples = 20000;
    Vec3d mean = Vec3d::Zero();
    int upperHalf = 0;
    int innerBall = 0;
    int coneUpperHalfOfCap = 0;
    const float coneCos = std::cos(40.0f * std::numbers::pi_v<float> / 180.0f);
    for (int n = 0; n < kSamples; ++n)
    {
        const std::uint32_t seed = ParticleSeed(1234, 0, static_cast<std::uint32_t>(n));
        const ParticleSpawnSample spread = SampleParticleSpawn(point, axis, seed);
        EXPECT_NEAR(spread.Velocity.Magnitude(), 1.0f, 1e-4f);
        mean += spread.Velocity;
        upperHalf += spread.Velocity.Dot(axis) > 0.0f ? 1 : 0;

        const ParticleSpawnSample inside = SampleParticleSpawn(ball, axis, seed);
        EXPECT_LE(inside.Offset.Magnitude(), 2.0f + 1e-4f);
        innerBall += inside.Offset.Magnitude() < 1.0f ? 1 : 0;

        const float along = SampleParticleSpawn(cone, axis, seed).Velocity.Dot(axis);
        EXPECT_GE(along, coneCos - 1e-4f) << "never outside the cone";
        coneUpperHalfOfCap += along > (1.0f + coneCos) * 0.5f ? 1 : 0;

        EXPECT_EQ(SampleParticleSpawn(point, axis, seed).Velocity, spread.Velocity) << "a seed is its sample";
    }
    const float n = static_cast<float>(kSamples);
    EXPECT_LT((mean / n).Magnitude(), 0.03f) << "every direction equally";
    EXPECT_NEAR(static_cast<float>(upperHalf) / n, 0.5f, 0.02f);
    EXPECT_NEAR(static_cast<float>(innerBall) / n, 0.125f, 0.01f) << "uniform in volume: half the radius, an eighth";
    EXPECT_NEAR(static_cast<float>(coneUpperHalfOfCap) / n, 0.5f, 0.02f) << "uniform over the cap's area";
}

TEST(ParticleRuntime, AScaledEffectStartsMovesAndLooksThatMuchSmaller)
{
    constexpr float kScale = 0.5f;
    constexpr Vec3d kAt(3.0f, 2.0f, 1.0f);
    struct Particle
    {
        Vec3d Offset;
        Vec3d Velocity;
    };
    const auto play = [&](float scale, std::vector<Particle>& particles, ParticleRenderFrame& frame) {
        ParticleTestContent content;
        const DataAssetHandle burst = content.Add("asset://fx/ball.sdata", R"({ "emitters": [ { "max_particles": 64,
            "bursts": [ { "count": 20 } ], "lifetime": [5, 5], "shape": "sphere", "radius": 2, "speed": [1, 4],
            "size": [0.2, 0.6] } ] })");
        ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = burst, .Point = kAt, .Seed = 9, .Scale = scale }));
        content.Advance(0.0);
        content.Advance(0.25);
        const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
        content.ForEachParticle([&](const ParticleEmitterView&, std::size_t p) {
            particles.push_back({ Vec3d(columns.PositionX[p], columns.PositionY[p], columns.PositionZ[p]) - kAt,
                                  Vec3d(columns.VelocityX[p], columns.VelocityY[p], columns.VelocityZ[p]) });
        });
        ParticleExtractor{}.Extract(content.Runtime, ParticleTestContent::CameraLooking(Vec3d(3.0f, 2.0f, 20.0f), kAt),
                                    nullptr, 64, frame);
    };
    std::vector<Particle> authored, scaled;
    ParticleRenderFrame authoredFrame, scaledFrame;
    play(1.0f, authored, authoredFrame);
    play(kScale, scaled, scaledFrame);

    ASSERT_EQ(authored.size(), 20u);
    ASSERT_EQ(scaled.size(), authored.size());
    for (std::size_t index = 0; index < authored.size(); ++index)
    {
        EXPECT_NEAR((scaled[index].Offset - authored[index].Offset * kScale).Magnitude(), 0.0f, 1e-5f);
        EXPECT_NEAR((scaled[index].Velocity - authored[index].Velocity * kScale).Magnitude(), 0.0f, 1e-5f);
    }
    const auto halfSizes = [](const ParticleRenderFrame& frame) {
        float sum = 0.0f;
        for (const ParticleRenderInstance& instance : frame.Instances)
            sum += instance.HalfSize;
        return sum;
    };
    ASSERT_EQ(scaledFrame.Instances.size(), authored.size());
    EXPECT_NEAR(halfSizes(scaledFrame), halfSizes(authoredFrame) * kScale, 1e-4f);
}

TEST(ParticleSampling, AppearanceIsTheSeedsAndTheTablesAlone)
{
    const ParticleEmitterDefinition emitter = ParticleTestContent::Compile(R"({ "emitters": [ {
        "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0.2, 0.4], "rotation": [10, 10], "spin": [90, 90],
        "size_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 0 } ],
        "flipbook": { "columns": 4, "rows": 4, "start_frame": [3, 5] } } ] })")->Emitters[0];
    for (std::uint32_t seed = 1; seed < 200; ++seed)
    {
        const ParticleAppearance young = ParticleAppearanceAt(emitter, seed, 0.0f, 0.0f);
        const ParticleAppearance old = ParticleAppearanceAt(emitter, seed, 1.0f, 0.5f);
        EXPECT_GE(young.HalfSize, 0.1f - 1e-6f);
        EXPECT_LE(young.HalfSize, 0.2f + 1e-6f);
        EXPECT_NEAR(old.HalfSize, young.HalfSize * 0.5f, 1e-5f);
        EXPECT_NEAR(young.Rotation, 10.0f * std::numbers::pi_v<float> / 180.0f, 1e-5f);
        EXPECT_NEAR(old.Rotation - young.Rotation, std::numbers::pi_v<float> / 2.0f, 1e-5f);
        EXPECT_GE(young.Frame, 3u);
        EXPECT_LE(young.Frame, 5u);
        EXPECT_EQ(young.Frame, old.Frame) << "a start frame does not change";
    }
}
