// What an emitter spawns as it moves and its clock runs: delay, loops, endless
// emission, particles along the path, no trail across a jump, inherited
// velocity, suspension, the clamp, and local space.

#include "ParticleTestContent.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
struct Spawned
{
    Vec3d Position;
    Vec3d Velocity;
    float Age = 0.0f;
};

std::vector<Spawned> Particles(const ParticleTestContent& content)
{
    std::vector<Spawned> out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t i) {
        out.push_back({ Vec3d(columns.PositionX[i], columns.PositionY[i], columns.PositionZ[i]),
                        Vec3d(columns.VelocityX[i], columns.VelocityY[i], columns.VelocityZ[i]), columns.Age[i] });
    });
    std::sort(out.begin(), out.end(), [](const Spawned& a, const Spawned& b) { return a.Position.X < b.Position.X; });
    return out;
}

constexpr const char* kTrail = R"({ "emitters": [ { "max_particles": 4096, "per_metre": 10,
    "lifetime": [100, 100] } ] })";
} // namespace

TEST(ParticleEmission, TheDelayHoldsBurstsAndTheRateAlike)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Emit(content.Add("asset://fx/late.sdata", R"({ "emitters": [ {
        "delay": 0.5, "bursts": [ { "count": 3 } ], "rate": 10, "duration": 1, "lifetime": [100, 100] } ] })"));
    content.Advance(0.4);
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u) << "nothing before the delay ends";
    content.Advance(0.2);
    EXPECT_EQ(content.Runtime.LiveParticles(), 4u) << "the burst at its time and the rate's first 0.1 s";
    content.Advance(1.0);
    EXPECT_EQ(content.Runtime.LiveParticles(), 13u) << "a second of rate at 10";
    EXPECT_TRUE(content.Runtime.Contains(effect));
}

TEST(ParticleEmission, ALoopRepeatsItsBurstsEveryDurationOverAnyPartitionOfTime)
{
    constexpr const char* kPulse = R"({ "emitters": [ { "max_particles": 64, "loop": true, "duration": 0.5,
        "bursts": [ { "count": 2 }, { "time": 0.25, "count": 1 } ], "lifetime": [100, 100] } ] })";
    for (const double step : { 0.05, 0.1, 0.275, 0.55 })
    {
        ParticleTestContent content;
        const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/pulse.sdata", kPulse), Vec3d::Zero());
        for (double t = 0.0; t < 1.1 - 1e-9; t += step)
            content.Follow(effect, Vec3d::Zero(), step);
        EXPECT_EQ(content.Runtime.LiveParticles(), 8u)
            << "cycles at 0, 0.5 and 1.0 with steps of " << step << ": three bursts of two and two of one";
    }
}

TEST(ParticleEmission, AnEndlessEmitterRunsUntilItsInstanceIsEnded)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(
        content.Add("asset://fx/steady.sdata", R"({ "emitters": [ { "rate": 10, "lifetime": [0.55, 0.55] } ] })"),
        Vec3d::Zero());
    for (int frame = 0; frame < 100; ++frame)
        content.Follow(effect, Vec3d::Zero(), 0.1);
    EXPECT_EQ(content.Runtime.LiveParticles(), 6u) << "ten seconds in, still emitting";
    content.Runtime.End(effect, ParticleEndPolicy::Expire);
    content.Hide(0.3);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u) << "an ended instance spawns nothing";
    EXPECT_GT(content.Runtime.LiveParticles(), 0u) << "what was spawned lives on";
    content.Hide(0.3);
    EXPECT_FALSE(content.Runtime.Contains(effect)) << "and the instance goes with its last particle";
}

TEST(ParticleEmission, ContinuingFinishesTheFiniteAndStopsTheEndless)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/both.sdata", R"({ "emitters": [
        { "rate": 10, "lifetime": [0.2, 0.2] },
        { "rate": 10, "duration": 1, "lifetime": [0.2, 0.2] } ] })"), Vec3d::Zero());
    content.Follow(effect, Vec3d::Zero(), 0.5);
    content.Runtime.End(effect, ParticleEndPolicy::Continue);
    content.Hide(0.3);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 3u) << "only the finite emitter carries on";
    EXPECT_EQ(content.Runtime.Find(effect)->Kind, ParticleInstanceKind::Transient);
    content.Hide(0.5);
    EXPECT_FALSE(content.Runtime.Contains(effect)) << "it ends once the finite one has";
}

TEST(ParticleEmission, DistanceEmissionSpreadsAlongThePathWithTheAgeOfEachPoint)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/trail.sdata", kTrail), Vec3d::Zero());
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u) << "standing still emits nothing";
    content.Follow(effect, Vec3d(1.0f, 0.0f, 0.0f), 0.1);
    const std::vector<Spawned> trail = Particles(content);
    ASSERT_EQ(trail.size(), 10u) << "ten a metre over one metre";
    for (std::size_t i = 0; i < trail.size(); ++i)
    {
        const float along = 0.1f * static_cast<float>(i + 1);
        EXPECT_NEAR(trail[i].Position.X, along, 1e-5f) << "evenly along the path, never all at its end";
        EXPECT_NEAR(trail[i].Age, 0.1f * (1.0f - along), 1e-6f) << "aged by the part of the step after it";
    }
}

TEST(ParticleEmission, DistanceEmissionIsTheSameOverAnyPartitionOfThePath)
{
    std::vector<std::vector<Spawned>> runs;
    for (const int frames : { 1, 3, 7 })
    {
        ParticleTestContent content;
        const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/trail.sdata", kTrail), Vec3d::Zero());
        for (int frame = 1; frame <= frames; ++frame)
            content.Follow(effect, Vec3d(2.15f * static_cast<float>(frame) / static_cast<float>(frames), 0.0f, 0.0f),
                           0.3 / frames);
        runs.push_back(Particles(content));
    }
    for (const std::vector<Spawned>& run : runs)
    {
        ASSERT_EQ(run.size(), 21u);
        for (std::size_t i = 0; i < run.size(); ++i)
        {
            EXPECT_NEAR(run[i].Position.X, runs.front()[i].Position.X, 1e-4f);
            EXPECT_NEAR(run[i].Age, runs.front()[i].Age, 1e-4f);
        }
    }
}

TEST(ParticleEmission, NoTrailIsDrawnAcrossAJumpOrAFrameTheAnchorWasHidden)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/trail.sdata", kTrail), Vec3d::Zero());
    content.Follow(effect, Vec3d(1.0f, 0.0f, 0.0f), 0.1);
    ASSERT_EQ(content.Runtime.LastUpdate().Spawned, 10u);

    content.Follow(effect, Vec3d(50.0f, 0.0f, 0.0f), 0.1, 1);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u) << "a teleport, seen as a new serial";
    content.Follow(effect, Vec3d(51.0f, 0.0f, 0.0f), 0.1, 1);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 10u) << "and the trail resumes from where it landed";
    for (const Spawned& particle : Particles(content))
        EXPECT_TRUE(particle.Position.X <= 1.0f + 1e-4f || particle.Position.X >= 50.0f - 1e-4f)
            << "nothing between the two ends of the jump, at " << particle.Position.X;

    content.Hide(0.1);
    content.Follow(effect, Vec3d(80.0f, 0.0f, 0.0f), 0.1, 1);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u) << "an anchor that was not drawn last frame may have moved anywhere";
}

TEST(ParticleEmission, ParticlesInheritAFractionOfTheEmittersVelocityButNotAcrossAJump)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/inherit.sdata", R"({ "emitters": [ {
        "max_particles": 4096, "rate": 100, "inherit_velocity": 0.5, "lifetime": [100, 100] } ] })"),
                                                     Vec3d::Zero());
    content.Follow(effect, Vec3d(1.0f, 0.0f, 0.0f), 0.1);
    for (const Spawned& particle : Particles(content))
        EXPECT_NEAR(particle.Velocity.X, 5.0f, 1e-4f) << "half of ten metres a second";
    content.Runtime.Clear();

    const ParticleEffectHandle jumping = content.Hold(content.Add("asset://fx/inherit2.sdata", R"({ "emitters": [ {
        "max_particles": 4096, "rate": 100, "inherit_velocity": 0.5, "lifetime": [100, 100] } ] })"),
                                                      Vec3d::Zero());
    content.Follow(jumping, Vec3d(30.0f, 0.0f, 0.0f), 0.1, 4);
    for (const Spawned& particle : Particles(content))
        EXPECT_FLOAT_EQ(particle.Velocity.X, 0.0f) << "a jump has no velocity to hand on";
}

TEST(ParticleEmission, SuspendingHoldsTheClockAndResumingCarriesOnWhereItStopped)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/second.sdata", R"({ "emitters": [ {
        "rate": 10, "duration": 1, "lifetime": [100, 100] } ] })"), Vec3d::Zero());
    content.Follow(effect, Vec3d::Zero(), 0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 5u);
    content.Runtime.SetSuspended(effect, true);
    for (int frame = 0; frame < 10; ++frame)
        content.Follow(effect, Vec3d::Zero(), 0.1);
    EXPECT_EQ(content.Runtime.LiveParticles(), 5u) << "suspended, it spawns nothing";
    EXPECT_DOUBLE_EQ(content.Runtime.Find(effect)->Emitters[0].Age, 0.5) << "and its clock holds";
    content.Runtime.SetSuspended(effect, false);
    content.Follow(effect, Vec3d::Zero(), 0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 10u) << "the second half of its window, no more";
    content.Follow(effect, Vec3d::Zero(), 0.5);
    EXPECT_EQ(content.Runtime.LiveParticles(), 10u);
}

TEST(ParticleEmission, ThePathPastTheClampIsStillCoveredWithAgesInsideTheStep)
{
    ParticleTestContent content;
    content.Runtime.Settings.MaxStepSeconds = 0.1f;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/trail.sdata", kTrail), Vec3d::Zero());
    content.Follow(effect, Vec3d(2.0f, 0.0f, 0.0f), 0.5);
    EXPECT_FLOAT_EQ(content.Runtime.LastUpdate().DroppedSeconds, 0.4f);
    const std::vector<Spawned> trail = Particles(content);
    ASSERT_EQ(trail.size(), 20u) << "a hitch leaves no gap in a trail";
    for (const Spawned& particle : trail)
        EXPECT_LE(particle.Age, 0.1f + 1e-6f) << "ages run over the step taken, not the time dropped";
}

TEST(ParticleEmission, LocalSpaceParticlesMoveAndTurnWithTheirEmitter)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/orbit.sdata", R"({ "emitters": [ {
        "bursts": [ { "count": 1 } ], "shape": "cone", "angle": 0, "speed": [1, 1], "lifetime": [100, 100] } ] })"),
                                                     Vec3d::Zero(), 1, ParticleSimulationSpace::Local);
    const Quatf quarter = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), 1.5707963f);
    content.Follow(effect, Vec3d(10.0f, 0.0f, 0.0f), 1.0, 0, quarter);
    const std::vector<Spawned> stored = Particles(content);
    ASSERT_EQ(stored.size(), 1u);
    EXPECT_NEAR(stored[0].Position.Y, 1.0f, 1e-5f) << "stored relative to the emitter, along its own up";

    bool visited = false;
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        ASSERT_NE(view.Local, nullptr) << "extraction places it through the emitter's frame";
        const Vec3d world = view.Local->Origin + view.Local->Rotation.RotateVector(stored[0].Position);
        EXPECT_NEAR(world.X, 9.0f, 1e-4f) << "the emitter's up turned a quarter about z points along -x";
        EXPECT_NEAR(world.Y, 0.0f, 1e-4f);
        visited = true;
    });
    EXPECT_TRUE(visited);

    content.Hide(0.1);
    std::size_t drawn = 0;
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView&) { ++drawn; });
    EXPECT_EQ(drawn, 0u) << "hidden with its anchor";
    EXPECT_EQ(content.Runtime.LiveParticles(), 1u) << "but still alive";
}

TEST(ParticleEmission, LocalSpaceGravityFollowsTheWorldWhateverTheEmittersTurn)
{
    ParticleTestContent content;
    const ParticleEffectHandle effect = content.Hold(content.Add("asset://fx/drop.sdata", R"({ "emitters": [ {
        "bursts": [ { "count": 1 } ], "gravity": 1, "lifetime": [100, 100] } ] })"),
                                                     Vec3d::Zero(), 1, ParticleSimulationSpace::Local);
    const Quatf upsideDown = Quatf::FromAxisAngle(Vec3d(1.0f, 0.0f, 0.0f), 3.14159265f);
    content.Follow(effect, Vec3d::Zero(), 0.0, 0, upsideDown);
    content.Follow(effect, Vec3d::Zero(), 1.0, 0, upsideDown);
    const std::vector<Spawned> stored = Particles(content);
    ASSERT_EQ(stored.size(), 1u);
    EXPECT_NEAR(stored[0].Position.Y, 0.5f * kParticleStandardGravity, 1e-3f)
        << "upside down, falling is up in the emitter's own space";
}
