// World-space particles through a link: the split at the crossing, the linked states that hold
// what crossed and their limit, the way back, trails, collision at an aperture, and equivalence
// across workers (docs/particles/runtime.md, "Through a link").

#include "../support/FarPlaces.h"
#include "LinkedZonesFixture.h"
#include "ParticleRibbonStream.h"
#include "ParticleTestContent.h"

#include <jobs/JobSystem.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <string>
#include <vector>

using namespace linked_zones;

namespace
{
constexpr LinkId kDoor{ 0xd1 };

// A faces -Z, 1 m above `roomDoor`; B faces -X, 1 m above `hallDoor`: a particle flying +Z through A
// comes out of B flying -X.
ResolvedLink DoorBetween(const Vec3d& roomDoor, const Vec3d& hallDoor, Vec2d half = Vec2d{ 1.0f, 2.0f },
                         std::uint32_t directions = DockDirectionBoth)
{
    return MakeResolvedLink(kDoor, At(roomDoor + Vec3d(0.0f, 1.0f, 0.0f)), At(hallDoor + Vec3d(0.0f, 1.0f, 0.0f), 90.0f),
                            half, directions);
}

ResolvedLink Door(Vec2d half = Vec2d{ 1.0f, 2.0f }, std::uint32_t directions = DockDirectionBoth)
{
    return DoorBetween(Vec3d::Zero(), far_places::HallDoorBeside(Vec3d::Zero()), half, directions);
}

ParticleEnvironment Through(const ResolvedLink& link)
{
    return { .Links = std::span<const ResolvedLink>(&link, 1) };
}

// One particle a burst, along `normal` at `speed`, its other motion in `extra`.
std::string Shot(float speed, std::string_view extra = {}, int emitters = 1)
{
    std::string out = R"({ "emitters": [ )";
    for (int emitter = 0; emitter < emitters; ++emitter)
        out += std::format(R"({}{{ "max_particles": 16, "bursts": [ {{ "count": 1 }} ], "lifetime": [10, 10],
            "shape": "cone", "angle": 0, "speed": [{}, {}] {}{} }})",
                           emitter == 0 ? "" : ", ", speed, speed, extra.empty() ? "" : ", ", extra);
    return out + " ] }";
}

struct Particle
{
    Vec3d Position;
    Vec3d Velocity;
    std::uint32_t Seed = 0;
};

std::vector<Particle> Particles(const ParticleTestContent& content)
{
    std::vector<Particle> out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t i) {
        out.push_back({ Vec3d(columns.PositionX[i], columns.PositionY[i], columns.PositionZ[i]),
                        Vec3d(columns.VelocityX[i], columns.VelocityY[i], columns.VelocityZ[i]), columns.Seed[i] });
    });
    return out;
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float tolerance, std::string_view what = {})
{
    EXPECT_LE((actual - expected).Magnitude(), tolerance)
        << what << ": (" << actual.X << ", " << actual.Y << ", " << actual.Z << ") against (" << expected.X << ", "
        << expected.Y << ", " << expected.Z << ")";
}

// A shot from in front of A along +Z, flown for `steps` of `seconds` each.
std::vector<Particle> Flown(std::string_view effect, const ParticleEnvironment& environment, int steps, double seconds,
                            Vec3d from = Vec3d(0.0f, 1.0f, -1.0f), Vec3d normal = Vec3d(0.0f, 0.0f, 1.0f))
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://shot.sdata", effect), from, 1, normal);
    for (int step = 0; step < steps; ++step)
        content.Runtime.Update(content.Effects, seconds, environment);
    return Particles(content);
}

std::uint32_t BlocksFor(std::uint32_t particles, std::uint32_t blockSize)
{
    return (particles + blockSize - 1) / blockSize;
}

// Every state an instance holds keeps ceil(n / B) blocks, and they are all the pool lends.
void ExpectBlocksHeldExactly(const ParticleTestContent& content, ParticleEffectHandle handle)
{
    const ParticleEffectInstance* instance = content.Runtime.Find(handle);
    ASSERT_NE(instance, nullptr);
    const std::uint32_t size = content.Runtime.Blocks().BlockSize();
    std::uint32_t blocks = 0;
    for (std::uint32_t emitter = 0; emitter < instance->EmitterCount; ++emitter)
        blocks += BlocksFor(instance->Emitters[emitter].Count, size);
    for (const ParticleLinkedState& linked : content.Runtime.LinkedStatesOf(*instance))
    {
        EXPECT_GT(linked.State.Count, 0u) << "a linked state retires with its last particle";
        blocks += BlocksFor(linked.State.Count, size);
    }
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), blocks);
}

// One frame of a held instance placed at `at`, drawn from a pose of `serial`.
void Frame(ParticleTestContent& content, ParticleEffectHandle handle, Vec3d at, std::uint32_t serial, double seconds,
           const ParticleEnvironment& environment, const Quatf& turn = Quatf::Identity())
{
    content.Runtime.Admit(content.Effects);
    content.Runtime.Place(handle, ParticleTestContent::FrameAt(at, turn), serial);
    content.Runtime.Advance(content.Effects, seconds, environment);
}

// The positions of the particles one state holds.
std::vector<Vec3d> PositionsIn(const ParticleTestContent& content, const ParticleEmitterState& state)
{
    std::vector<Vec3d> positions;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.Runtime.ForEachRun(state, [&](std::size_t first, std::uint32_t count) {
        for (std::size_t p = first; p < first + count; ++p)
            positions.emplace_back(columns.PositionX[p], columns.PositionY[p], columns.PositionZ[p]);
    });
    return positions;
}

const Quatf kAimedAlongZ = Quatf::FromAxisAngle(Vec3d(1.0f, 0.0f, 0.0f), ToRadians(90.0f));
} // namespace

// With gravity and drag, a particle split at the crossing ends where the link's
// mapping puts the end of its unsplit flight: an upright link keeps world gravity.
TEST(ParticleLink, AParticleCrossingMidStepEndsWhereTheMappingPutsItsWholeFlight)
{
    const ResolvedLink door = Door();
    ASSERT_TRUE(door.Upright);
    const std::string shot = Shot(4.0f, R"("gravity": 0.5, "drag": 0.5)");
    const std::vector<Particle> unsplit = Flown(shot, {}, 1, 0.5);
    ASSERT_EQ(unsplit.size(), 1u);
    ASSERT_GT(unsplit[0].Position.Z, 0.0f) << "its whole flight passes the aperture's plane";

    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://shot.sdata", shot), Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.Update(content.Effects, 0.5, Through(door));
    EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 1u);
    const std::vector<Particle> crossed = Particles(content);
    ASSERT_EQ(crossed.size(), 1u);
    ExpectNear(crossed[0].Position, door.AToB.TransformPoint(unsplit[0].Position), 1e-4f, "position");
    ExpectNear(crossed[0].Velocity, door.AToB.Rotation.RotateVector(unsplit[0].Velocity), 1e-4f, "velocity");
    EXPECT_EQ(crossed[0].Seed, unsplit[0].Seed) << "the particle that crossed is the one that would have flown on";
}

TEST(ParticleLink, WhereAParticleCrossesDoesNotDependOnHowTheStepIsSplit)
{
    const ResolvedLink door = Door();
    const std::string shot = Shot(4.0f, R"("drag": 0.3)");
    const std::vector<Particle> straight = Flown(shot, {}, 1, 0.6);
    ASSERT_EQ(straight.size(), 1u);
    const Vec3d expected = door.AToB.TransformPoint(straight[0].Position);
    for (const int steps : { 1, 3, 4, 6, 12 })
    {
        const std::vector<Particle> crossed = Flown(shot, Through(door), steps, 0.6 / steps);
        ASSERT_EQ(crossed.size(), 1u) << steps;
        ExpectNear(crossed[0].Position, expected, 1e-4f, std::format("{} steps", steps));
    }
}

// What crosses goes on in a state of its own beside the emitter's, bounded on
// its own side; the state retires with its last particle and the instance with all.
TEST(ParticleLink, ALinkedStateHoldsWhatCrossedAndRetiresWithItsLastParticle)
{
    const ResolvedLink door = Door();
    ParticleTestContent content({ .Particles = 256, .BlockSize = 8, .Effects = 8, .SpawnRequests = 8 });
    const DataAssetHandle spray = content.Add("asset://spray.sdata", R"({ "emitters": [ { "max_particles": 64,
        "bursts": [ { "count": 40 } ], "lifetime": [0.8, 1.5], "shape": "cone", "angle": 20, "speed": [2, 6] } ] })");
    const ParticleEffectHandle handle = content.Emit(spray, Vec3d(0.0f, 1.0f, -0.6f), 3, Vec3d(0.0f, 0.0f, 1.0f));
    ExpectBlocksHeldExactly(content, handle);

    bool sawLinked = false;
    std::uint32_t linkedBefore = 0;
    for (int frame = 0; frame < 40 && content.Runtime.Contains(handle); ++frame)
    {
        content.Runtime.Update(content.Effects, 0.05, Through(door));
        if (!content.Runtime.Contains(handle))
            break;
        ExpectBlocksHeldExactly(content, handle);
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
        ASSERT_LE(states.size(), 1u);
        const std::uint32_t linked = states.size() == 1 ? states[0].State.Count : 0;
        EXPECT_LE(linked, linkedBefore + content.Runtime.LastUpdate().Crossings) << "a linked state emits nothing";
        linkedBefore = linked;
        if (states.empty())
            continue;
        sawLinked = true;
        EXPECT_EQ(states[0].Link, kDoor);
        EXPECT_EQ(states[0].Entered, DockSide::A);
        EXPECT_EQ(states[0].Emitter, 0u);
        EXPECT_GT(states[0].State.Bounds.Min.X, 30.0f) << "its bounds hold the far side alone";
        if (instance.Emitters[0].Count > 0)
        {
            EXPECT_LT(instance.Emitters[0].Bounds.Max.X, 10.0f);
        }
    }
    EXPECT_TRUE(sawLinked);
    EXPECT_FALSE(content.Runtime.Contains(handle)) << "the instance retires once every state has";
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
}

// The far side's particles are culled by their own bounds: a camera looking at
// the door they went through does not draw them.
TEST(ParticleLink, ALinkedStateIsCulledByItsOwnBounds)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle pair = content.Add("asset://pair.sdata", R"({ "emitters": [ { "max_particles": 4,
        "bursts": [ { "count": 2 } ], "lifetime": [10, 10], "shape": "cone", "angle": 0, "speed": [4, 4],
        "size": [0.2, 0.2] } ] })");
    const ParticleEffectHandle handle =
        content.Emit(pair, Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    const CameraRenderData atTheDoor =
        ParticleTestContent::CameraLooking(Vec3d(0.0f, 1.0f, -3.0f), Vec3d(0.0f, 1.0f, 0.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, atTheDoor, nullptr, 1000, frame);
    ASSERT_EQ(frame.EmittersVisible, 1u) << "in front of the door before they cross";

    content.Runtime.Update(content.Effects, 0.5, Through(door));
    ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 2u);
    ASSERT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), 1u);
    extractor.Extract(content.Runtime, atTheDoor, nullptr, 1000, frame);
    EXPECT_EQ(frame.EmittersVisible, 0u);
    EXPECT_EQ(frame.EmittersCulled, 1u) << "40 m away, and no bounds stretched back across the link";
}

TEST(ParticleLink, WhatCrossedIsDrawnInTheColorOfItsEffect)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle spray = content.Add("asset://spray.sdata", R"({ "emitters": [ { "max_particles": 4,
        "bursts": [ { "count": 2 } ], "lifetime": [10, 10], "shape": "cone", "angle": 0, "speed": [4, 4] } ] })");
    const ParticleEffectHandle handle = content.Emit(spray, Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.SetColor(handle, Vec3d(1.0f, 0.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, Through(door));
    ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 2u);
    std::uint32_t drawn = 0;
    content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        drawn += view.State.Count;
        EXPECT_EQ(view.Color, Vec3d(1.0f, 0.0f, 0.0f));
    });
    EXPECT_EQ(drawn, 2u);
}

// Four linked states an instance at most: the fifth emitter's particle expires at the aperture, counted.
TEST(ParticleLink, PastTheLinkedStateLimitAParticleExpiresAtTheApertureAndIsCounted)
{
    const ResolvedLink door = Door();
    for (const int emitters : { 4, 5 })
    {
        ParticleTestContent content;
        const ParticleEffectHandle handle =
            content.Emit(content.Add("asset://fan.sdata", Shot(4.0f, {}, emitters)), Vec3d(0.0f, 1.0f, -1.0f), 1,
                         Vec3d(0.0f, 0.0f, 1.0f));
        content.Runtime.Update(content.Effects, 0.5, Through(door));
        const ParticleUpdateStats& stats = content.Runtime.LastUpdate();
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
        EXPECT_EQ(states.size(), kMaxLinkedParticleStates) << emitters;
        EXPECT_EQ(stats.Crossings, 4u) << emitters;
        EXPECT_EQ(stats.RefusedCrossings, emitters == 5 ? 1u : 0u) << emitters;
        EXPECT_EQ(stats.Expired, emitters == 5 ? 1u : 0u) << emitters;
        EXPECT_EQ(content.Runtime.LiveParticles(), 4u) << emitters;
        EXPECT_EQ(instance.Emitters[emitters - 1].Count, 0u) << emitters;
        for (std::uint32_t linked = 0; linked < states.size(); ++linked)
        {
            EXPECT_EQ(states[linked].Emitter, linked) << "what is already held is not disturbed";
            EXPECT_EQ(states[linked].State.Count, 1u);
        }
    }
}

// Pushed back into the aperture it came out of, a particle returns to its emitter's own state.
TEST(ParticleLink, AParticleCrossingBackReturnsToItsEmittersState)
{
    const ResolvedLink door = Door(Vec2d{ 3.0f, 3.0f });
    ParticleTestContent content;
    const ParticleEffectHandle handle =
        content.Emit(content.Add("asset://back.sdata", Shot(2.0f, R"("acceleration": [4, 0, 0])")),
                     Vec3d(0.0f, 1.0f, -0.5f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    int crossings = 0;
    for (int frame = 0; frame < 40 && crossings < 2; ++frame)
    {
        content.Runtime.Update(content.Effects, 0.05, Through(door));
        const std::uint32_t crossed = content.Runtime.LastUpdate().Crossings;
        EXPECT_LE(crossed, 1u);
        crossings += static_cast<int>(crossed);
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        EXPECT_EQ(content.Runtime.LinkedStatesOf(instance).size(), crossings == 1 ? 1u : 0u) << "frame " << frame;
        EXPECT_EQ(instance.Emitters[0].Count, crossings == 1 ? 0u : 1u) << "frame " << frame;
    }
    ASSERT_EQ(crossings, 2);
    const std::vector<Particle> home = Particles(content);
    ASSERT_EQ(home.size(), 1u);
    EXPECT_LT(home[0].Position.Z, 0.0f) << "back in front of A";
    EXPECT_LT(home[0].Velocity.Z, 0.0f) << "flying away from it";
    EXPECT_LT(std::abs(home[0].Position.X), 3.0f);
}

// A link lets in only the way its Directions say, and only at an aperture's front.
TEST(ParticleLink, AParticleCrossesOnlyWhereTheLinkLetsItInFromTheFront)
{
    const ResolvedLink oneWay = Door(Vec2d{ 1.0f, 2.0f }, DockDirectionAToB);
    const std::string shot = Shot(4.0f);
    {
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://shot.sdata", shot), Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
        content.Runtime.Update(content.Effects, 0.5, Through(oneWay));
        EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 1u) << "A to B is let in";
    }
    {
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://shot.sdata", shot), Vec3d(39.0f, 1.0f, 0.0f), 1, Vec3d(1.0f, 0.0f, 0.0f));
        content.Runtime.Update(content.Effects, 0.5, Through(oneWay));
        EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 0u) << "B to A is not";
        const std::vector<Particle> through = Particles(content);
        ASSERT_EQ(through.size(), 1u);
        EXPECT_NEAR(through[0].Position.X, 41.0f, 1e-4f) << "it flies on past B's plane";
    }
    {
        const ResolvedLink door = Door();
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://shot.sdata", shot), Vec3d(0.0f, 1.0f, 1.0f), 1, Vec3d(0.0f, 0.0f, -1.0f));
        content.Runtime.Update(content.Effects, 0.5, Through(door));
        EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 0u) << "from behind A is no crossing";
        const std::vector<Particle> behind = Particles(content);
        ASSERT_EQ(behind.size(), 1u);
        EXPECT_NEAR(behind[0].Position.Z, -1.0f, 1e-4f);
    }
}

// Two apertures facing each other 2 m apart: a step long enough to pass A twice passes it once.
TEST(ParticleLink, AParticleCrossesOnceAStepAtMost)
{
    const ResolvedLink facing =
        MakeResolvedLink(kDoor, At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(0.0f, 1.0f, -2.0f), 180.0f));
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://shot.sdata", Shot(10.0f)), Vec3d(0.0f, 1.0f, -1.0f), 1,
                       Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.Update(content.Effects, 0.5, Through(facing));
    EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 1u);
    const std::vector<Particle> crossed = Particles(content);
    ASSERT_EQ(crossed.size(), 1u);
    EXPECT_NEAR(crossed[0].Position.Z, 2.0f, 1e-4f) << "out of B, then 4 m on through A's plane from behind";
}

// An anchor carried through a link lays its trail up to the entry and on from the
// exit with the spacing it keeps anywhere; what it laid before stays on its side.
TEST(ParticleLink, ATrailLaidThroughALinkHasNoGap)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [ { "max_particles": 256,
        "per_metre": 20, "lifetime": [10, 10], "speed": [0, 0] } ] })");
    const ParticleEffectHandle handle = content.Hold(trail, Vec3d(0.0f, 1.0f, -0.98f));
    const auto frame = [&](Vec3d at, std::uint32_t serial) {
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(handle, ParticleTestContent::FrameAt(at), serial);
        content.Runtime.Advance(content.Effects, 0.1, Through(door));
    };
    frame(Vec3d(0.0f, 1.0f, -0.5f), 0);
    ASSERT_EQ(content.Runtime.LastUpdate().Spawned, 9u);

    content.Runtime.NoteRelocation(handle, 1, door.AToB);
    frame(door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 0.5f)), 1);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 20u) << "half a metre each side";
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 0u);
    const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
    const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
    ASSERT_EQ(states.size(), 1u);
    EXPECT_EQ(states[0].Entered, DockSide::B) << "the side it left is back through B";
    EXPECT_EQ(states[0].State.Count, 19u);
    EXPECT_EQ(instance.Emitters[0].Count, 10u);

    std::vector<float> near;
    std::vector<float> far;
    for (const Particle& particle : Particles(content))
    {
        if (particle.Position.Z < 0.0f && std::abs(particle.Position.X) < 1e-4f)
            near.push_back(particle.Position.Z);
        else
        {
            EXPECT_NEAR(particle.Position.Z, 0.0f, 1e-4f);
            far.push_back(40.0f - particle.Position.X);
        }
    }
    ASSERT_EQ(near.size(), 19u);
    ASSERT_EQ(far.size(), 10u);
    std::ranges::sort(near);
    std::ranges::sort(far);
    EXPECT_GE(near.front(), -0.98f - 1e-4f) << "nothing laid before moved";
    for (std::size_t i = 1; i < near.size(); ++i)
        EXPECT_NEAR(near[i] - near[i - 1], 0.05f, 1e-3f);
    for (std::size_t i = 1; i < far.size(); ++i)
        EXPECT_NEAR(far[i] - far[i - 1], 0.05f, 1e-3f);
    EXPECT_NEAR(-near.back() + far.front(), 0.05f, 1e-3f) << "across the link, the spacing it keeps anywhere";
}

// The drawn pose may change serial a frame after the relocation was recorded.
TEST(ParticleLink, ARelocationDrawnAFrameLaterIsStillAPath)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [ { "max_particles": 256,
        "per_metre": 20, "lifetime": [10, 10], "speed": [0, 0] } ] })");
    const ParticleEffectHandle handle = content.Hold(trail, Vec3d(0.0f, 1.0f, -0.98f));
    const auto frame = [&](Vec3d at, std::uint32_t serial) {
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(handle, ParticleTestContent::FrameAt(at), serial);
        content.Runtime.Advance(content.Effects, 0.1, Through(door));
    };
    frame(Vec3d(0.0f, 1.0f, -0.5f), 0);

    content.Runtime.NoteRelocation(handle, 1, door.AToB);
    frame(Vec3d(0.0f, 1.0f, -0.5f), 0);
    frame(door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 0.5f)), 1);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 20u) << "half a metre each side";
    EXPECT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), 1u);
}

// A local-space instance's particles move with its frame: a relocation is a jump, as before links.
TEST(ParticleLink, ALocalSpaceInstanceJumpsThroughALink)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [ { "max_particles": 256,
        "per_metre": 20, "lifetime": [10, 10], "speed": [0, 0] } ] })");
    const ParticleEffectHandle handle =
        content.Hold(trail, Vec3d(0.0f, 1.0f, -1.0f), 1, ParticleSimulationSpace::Local);
    content.Runtime.NoteRelocation(handle, 1, door.AToB);
    content.Runtime.Admit(content.Effects);
    content.Runtime.Place(handle, ParticleTestContent::FrameAt(door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 0.5f))), 1);
    content.Runtime.Advance(content.Effects, 0.1, Through(door));
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u);
    EXPECT_TRUE(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).empty());
}

namespace
{
// Static geometry the particles collide with, and the local collision sets the links of a test hold.
class ParticleAgainstWorldTest : public ::testing::Test
{
protected:
    ParticleAgainstWorldTest() { Physics.SetShapeCache(&Shapes); }

    void Box(const Vec3d& centre, const Vec3d& half)
    {
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(body);
    }

    struct Flight
    {
        std::vector<Particle> Left;
        ParticleUpdateStats Stats;
    };

    // One particle from in front of A along +Z at `speed`, its collision (and other motion) in `extra`,
    // for half a second.
    Flight Fly(float speed, std::string_view extra, std::span<const ResolvedLink> links,
               const LocalCollisionSets* sets = nullptr, std::uint32_t rays = ParticleSettings{}.MaxCollisionRays)
    {
        ParticleTestContent content;
        content.Runtime.Settings.MaxCollisionRays = rays;
        (void)content.Emit(content.Add("asset://pellet.sdata", Shot(speed, extra)), Vec3d(0.0f, 1.0f, -1.0f), 1,
                           Vec3d(0.0f, 0.0f, 1.0f));
        content.Runtime.Update(content.Effects, 0.5, { .Collision = &Queries, .Links = links, .LocalCollision = sets });
        return { Particles(content), content.Runtime.LastUpdate() };
    }

    PhysicsWorld Physics;
    CollisionShapeCache Shapes;
    PhysicsQueries Queries{ Physics };
    LocalCollisionSets Sets{ Physics, Shapes };
};

constexpr std::string_view kStopsOnContact = R"("collides": true, "on_contact": "stop", "size": [0.1, 0.1])";

// A room whose door is set flat on its wall, and a hall whose door is set flat on
// its own, resolved and given local collision sets as a running world does.
class ParticleThroughFlushWallTest : public ParticleAgainstWorldTest
{
protected:
    static constexpr ZoneId kRoom{ 0x91 };
    static constexpr ZoneId kHall{ 0x92 };
    static constexpr PersistentEntityId kRoomAperture{ 0x30 };
    static constexpr PersistentEntityId kHallAperture{ 0x40 };

    void SetUp() override
    {
        Zones.Import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
        Zones.Import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
        Zones.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
        Zones.Resolve();
        ASSERT_EQ(Zones.Links().Active().size(), 1u);
        Box(Vec3d(0.0f, 1.0f, 0.25f), Vec3d(6.0f, 4.0f, 0.25f));
        Box(Vec3d(40.25f, 1.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
        Sets.Reconcile(Zones.Links().Active());
        (void)Sets.BuildPending();
        ASSERT_TRUE(Sets.Find({ kDoor, DockSide::A }));
    }

    std::vector<Particle> Fired(Vec3d from, ParticleUpdateStats* stats = nullptr)
    {
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://pellet.sdata", Shot(4.0f, R"("collides": true, "on_contact": "stop")")),
                           from, 1, Vec3d(0.0f, 0.0f, 1.0f));
        content.Runtime.Update(content.Effects, 0.5,
                               { .Collision = &Queries, .Links = Zones.Links().Active(), .LocalCollision = &Sets });
        if (stats != nullptr)
            *stats = content.Runtime.LastUpdate();
        return Particles(content);
    }

    LinkedZones Zones;
};
} // namespace

TEST_F(ParticleThroughFlushWallTest, AColliderPassesADoorSetFlatOnItsWall)
{
    ParticleUpdateStats stats;
    const std::vector<Particle> crossed = Fired(Vec3d(0.0f, 1.0f, -1.0f), &stats);
    EXPECT_EQ(stats.Crossings, 1u);
    EXPECT_EQ(stats.Collisions, 0u) << "neither wall a door is set on is met through it";
    ASSERT_EQ(crossed.size(), 1u);
    ExpectNear(crossed[0].Position, Vec3d(39.0f, 1.0f, 0.0f), 1e-3f, "a metre out of the hall's door");
    ExpectNear(crossed[0].Velocity, Vec3d(-4.0f, 0.0f, 0.0f), 1e-3f, "turned with it");
}

TEST_F(ParticleThroughFlushWallTest, BesideTheDoorAColliderStopsOnTheWall)
{
    ParticleUpdateStats stats;
    const std::vector<Particle> stopped = Fired(Vec3d(1.6f, 1.0f, -1.0f), &stats);
    EXPECT_EQ(stats.Crossings, 0u);
    EXPECT_EQ(stats.Collisions, 1u);
    ASSERT_EQ(stopped.size(), 1u);
    EXPECT_LT(stopped[0].Position.Z, 0.0f);
    EXPECT_GT(stopped[0].Position.Z, -0.1f);
}

// One decision, the ray's: an aperture a particle only sees, its far zone drawn and not played in,
// is crossed as one that a traveller meets is, and a wall standing behind its plane does not stop the
// particle at the plane before it crosses.
TEST_F(ParticleAgainstWorldTest, AColliderCrossesALinkOnlySeenWhereTheWallBehindItsPlaneLeavesNoOpening)
{
    ResolvedLink door = Door();
    door.ParticipationB = { .Visible = true };
    ASSERT_TRUE(ShowsWayThrough(door, DockSide::A));
    ASSERT_FALSE(ExitInPhysics(door, DockSide::A));
    Box(Vec3d(0.0f, 1.0f, 0.26f), Vec3d(6.0f, 4.0f, 0.25f));
    const ResolvedLink links[] = { door };
    for (const LocalCollisionSets* sets : std::array<const LocalCollisionSets*, 2>{ nullptr, &Sets })
    {
        const Flight flight = Fly(4.0f, kStopsOnContact, links, sets);
        EXPECT_EQ(flight.Stats.Crossings, 1u) << (sets != nullptr);
        EXPECT_EQ(flight.Stats.Collisions, 0u) << (sets != nullptr);
        ASSERT_EQ(flight.Left.size(), 1u);
        ExpectNear(flight.Left[0].Position, Vec3d(39.0f, 1.0f, 0.0f), 1e-3f, "a metre out of the hall's door");
    }
}

// A link only a traveller meets is not one a particle crosses: the wall past it is struck, not flown through.
TEST_F(ParticleAgainstWorldTest, ALinkOnlyATravellerMeetsDoesNotLetAColliderThroughAWallBeyondIt)
{
    ResolvedLink travelOnly = Door();
    travelOnly.ParticipationB = { .Physics = true };
    ASSERT_TRUE(ExitInPhysics(travelOnly, DockSide::A));
    ASSERT_FALSE(ShowsWayThrough(travelOnly, DockSide::A));
    const ResolvedLink shown =
        MakeResolvedLink(LinkId{ 0xd2 }, At(Vec3d(0.0f, 1.0f, 3.0f)), At(Vec3d(80.0f, 1.0f, 0.0f), 90.0f));
    Box(Vec3d(0.0f, 1.0f, 2.25f), Vec3d(6.0f, 4.0f, 0.25f));
    for (const std::vector<ResolvedLink>& links : { std::vector<ResolvedLink>{ travelOnly },
                                                    std::vector<ResolvedLink>{ travelOnly, shown } })
    {
        const Flight flight = Fly(10.0f, kStopsOnContact, links);
        EXPECT_EQ(flight.Stats.Crossings, 0u) << links.size();
        EXPECT_EQ(flight.Stats.Collisions, 1u) << links.size();
        ASSERT_EQ(flight.Left.size(), 1u);
        EXPECT_LT(flight.Left[0].Position.Z, 2.0f) << "it stops on the wall at z = 2";
        EXPECT_GT(flight.Left[0].Position.Z, 1.8f) << links.size();
    }
}

// What stands in front of the exit is struck once crossed, from the exit.
TEST_F(ParticleAgainstWorldTest, ABounceAfterACrossingIsMetFromTheExit)
{
    Box(Vec3d(39.15f, 1.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
    const ResolvedLink door = Door();
    const ResolvedLink links[] = { door };
    const Flight flight = Fly(4.0f, R"("collides": true, "restitution": 1, "friction": 0, "size": [0.1, 0.1])", links);
    EXPECT_EQ(flight.Stats.Crossings, 1u);
    EXPECT_EQ(flight.Stats.Collisions, 1u);
    ASSERT_EQ(flight.Left.size(), 1u);
    EXPECT_NEAR(flight.Left[0].Velocity.X, 4.0f, 1e-3f) << "turned by the wall in the hall, not by the one behind A";
    EXPECT_GT(flight.Left[0].Position.X, 39.45f);
    EXPECT_LT(flight.Left[0].Position.X, 40.0f);
}

// With no ray to spend a particle cannot be swept, so it is skipped or destroyed as its emitter chose;
// one skipped still crosses an aperture its chord reaches.
TEST_F(ParticleAgainstWorldTest, WithNoRayLeftASkippedParticleStillCrossesAndADestroyedOneDoesNot)
{
    const ResolvedLink door = Door();
    const ResolvedLink links[] = { door };
    const Flight skipped = Fly(4.0f, R"("collides": true, "out_of_rays": "skip")", links, nullptr, 0);
    EXPECT_EQ(skipped.Stats.RaysCast, 0u);
    EXPECT_EQ(skipped.Stats.RaysRefused, 1u);
    EXPECT_EQ(skipped.Stats.Crossings, 1u);
    ASSERT_EQ(skipped.Left.size(), 1u);
    ExpectNear(skipped.Left[0].Position, Vec3d(39.0f, 1.0f, 0.0f), 1e-3f, "carried through");
    ExpectNear(skipped.Left[0].Velocity, Vec3d(-4.0f, 0.0f, 0.0f), 1e-3f, "turned with it");

    const Flight destroyed = Fly(4.0f, R"("collides": true, "out_of_rays": "destroy")", links, nullptr, 0);
    EXPECT_EQ(destroyed.Stats.DestroyedOutOfRays, 1u);
    EXPECT_EQ(destroyed.Stats.Crossings, 0u);
    EXPECT_TRUE(destroyed.Left.empty());
}

namespace
{
struct Played
{
    ParticleStateBytes Bytes;
    std::uint32_t Crossings = 0;
    std::uint32_t Collisions = 0;
    // The most linked states the anchored trail held, and whether the paused instance held any.
    std::size_t TrailLinkedStates = 0;
    bool PausedHoldingLinkedStates = false;
};

// Wandering smoke away from any aperture, a wandering spray and a colliding one through the door, a trail
// whose anchor is carried through it laying spawns on both sides, and an instance that pauses holding what
// crossed, played with every column and bound kept.
Played PlayedThrough(std::span<const ResolvedLink> links, JobSystem* jobs, int frames,
                     const Vec3d& place = Vec3d::Zero())
{
    PhysicsWorld physics;
    CollisionShapeCache shapes;
    physics.SetShapeCache(&shapes);
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(400.0f, 0.25f, 400.0f));
    floor.Position = place + Vec3d(0.0f, -0.25f, 0.0f);
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    (void)physics.AddBody(floor);
    const PhysicsQueries queries(physics);

    ParticleTestContent content({ .Particles = 131072, .BlockSize = 32, .Effects = 16, .SpawnRequests = 16 });
    const std::string wander = R"("max_particles": 9000, "rate": 4000, "duration": 1000, "lifetime": [1.5, 2.5],
        "shape": "cone", "angle": 40, "speed": [1, 4], "drag": 0.4, "gravity": 0.3, "wind": 1,
        "turbulence": 0.5, "turbulence_frequency": 2)";
    const DataAssetHandle smoke = content.Add("asset://smoke.sdata", R"({ "emitters": [
        { )" + wander + R"( }, { )" + wander + R"(, "render": "ribbon" } ] })");
    const std::string spray = R"("max_particles": 3000, "rate": 1500, "duration": 1000, "lifetime": [1, 2],
        "shape": "cone", "angle": 25, "speed": [2, 5], "drag": 0.2, "gravity": 0.2, "turbulence": 0.3)";
    const DataAssetHandle doorway = content.Add("asset://doorway.sdata", R"({ "emitters": [
        { )" + spray + R"( }, { )" + spray + R"(, "render": "ribbon" } ] })");
    const DataAssetHandle pellets = content.Add("asset://pellets.sdata", R"({ "emitters": [
        { "max_particles": 3000, "rate": 800, "duration": 1000, "lifetime": [1, 2], "shape": "cone", "angle": 30,
          "speed": [2, 5], "gravity": 1, "collides": true, "restitution": 0.5, "size": [0.05, 0.1] },
        { )" + spray + R"( } ] })");
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [
        { )" + wander + R"(, "per_metre": 40 } ] })");
    const DataAssetHandle sleeper = content.Add("asset://sleeper.sdata", R"({ "when_unseen": "pause", "emitters": [
        { )" + spray + R"( } ] })");
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = place + Vec3d(-30.0f, 0.0f, -30.0f), .Seed = 11 });
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = place + Vec3d(30.0f, 0.0f, -30.0f), .Seed = 12 });
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = place + Vec3d(0.0f, 0.0f, -60.0f), .Seed = 13 });
    (void)content.Runtime.Enqueue(
        { .Effect = doorway, .Point = place + Vec3d(0.0f, 1.0f, -1.5f), .Normal = Vec3d(0.0f, 0.0f, 1.0f), .Seed = 14 });
    (void)content.Runtime.Enqueue(
        { .Effect = pellets, .Point = place + Vec3d(0.0f, 1.0f, -2.0f), .Normal = Vec3d(0.0f, 0.0f, 1.0f), .Seed = 15 });
    const ParticleEffectHandle trailer = content.Hold(trail, place + Vec3d(0.0f, 1.0f, -3.0f), 16);
    const ParticleEffectHandle paused = content.Hold(sleeper, place + Vec3d(0.0f, 1.0f, -1.5f), 17);

    constexpr int kFirstUnseenFrame = 50;
    const ResolvedLink door = DoorBetween(place, far_places::HallDoorBeside(place));
    const ParticleViewer lookingAway =
        ParticleTestContent::ViewerOf(ParticleTestContent::CameraLooking(place + Vec3d(0.0f, 5000.0f, 0.0f),
                                                                         place + Vec3d(0.0f, 6000.0f, 0.0f)));
    Played played;
    std::uint32_t serial = 0;
    for (int frame = 0; frame < frames; ++frame)
    {
        // The trail's anchor walks into the door at 3 m/s and is carried out of the other side.
        const double along = -3.0 + 0.05 * frame;
        const bool carried = along >= 0.0;
        if (carried && serial == 0)
            content.Runtime.NoteRelocation(trailer, ++serial, door.AToB);
        const Vec3d at = carried ? door.AToB.TransformPoint(place + Vec3d(0.0f, 1.0f, static_cast<float>(along)))
                                 : place + Vec3d(0.0f, 1.0f, static_cast<float>(along));
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(trailer, ParticleTestContent::FrameAt(at), serial);
        content.Runtime.Place(paused, ParticleTestContent::FrameAt(place + Vec3d(0.0f, 1.0f, -1.5f), kAimedAlongZ), 0);
        content.Runtime.Advance(content.Effects, 1.0 / 60.0 + 0.0013 * (frame % 3),
                                { .Collision = &queries,
                                  .Wind = Vec3d(0.5f, 0.0f, 0.2f),
                                  .Viewers = frame >= kFirstUnseenFrame ? std::span<const ParticleViewer>(&lookingAway, 1)
                                                                        : std::span<const ParticleViewer>{},
                                  .Jobs = jobs,
                                  .Links = links });
        played.Crossings += content.Runtime.LastUpdate().Crossings;
        played.Collisions += content.Runtime.LastUpdate().Collisions;
        played.TrailLinkedStates =
            std::max(played.TrailLinkedStates, content.Runtime.LinkedStatesOf(*content.Runtime.Find(trailer)).size());
    }
    const ParticleEffectInstance& sleeping = *content.Runtime.Find(paused);
    played.PausedHoldingLinkedStates =
        sleeping.Activity == ParticleActivity::Paused && !content.Runtime.LinkedStatesOf(sleeping).empty();
    played.Bytes = content.StateBytes();
    return played;
}
} // namespace

TEST(ParticleLink, ParticlesThroughALinkMatchTheSerialStepAcrossWorkers)
{
    const ResolvedLink door = Door();
    const std::span<const ResolvedLink> links(&door, 1);
    const Played serial = PlayedThrough(links, nullptr, 100);
    ASSERT_GT(serial.Crossings, 1000u);
    ASSERT_GT(serial.Collisions, 0u) << "colliding particles among them";
    ASSERT_GT(serial.TrailLinkedStates, 0u) << "the anchor's spawns on the near side of the link";
    ASSERT_TRUE(serial.PausedHoldingLinkedStates);
    ASSERT_GE(serial.Bytes.Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to move across workers";
    for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
    {
        JobSystem jobs(workers);
        EXPECT_TRUE(PlayedThrough(links, &jobs, 100).Bytes.BitwiseEqual(serial.Bytes)) << workers << " workers";
    }
}

TEST(ParticleLink, FourKilometresOutParticlesThroughALinkStillMatchTheSerialStepAcrossWorkers)
{
    const Vec3d roomDoor = far_places::PlaceOut(4000.0f, 1);
    const ResolvedLink door = DoorBetween(roomDoor, far_places::HallDoorBeside(roomDoor));
    const std::span<const ResolvedLink> links(&door, 1);
    const Played serial = PlayedThrough(links, nullptr, 60, roomDoor);
    ASSERT_GT(serial.Crossings, 100u);
    ASSERT_GT(serial.Collisions, 0u);
    ASSERT_GE(serial.Bytes.Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to move across workers";
    for (const std::uint32_t workers : { 0u, 3u })
    {
        JobSystem jobs(workers);
        EXPECT_TRUE(PlayedThrough(links, &jobs, 60, roomDoor).Bytes.BitwiseEqual(serial.Bytes)) << workers << " workers";
    }
}

// Each flies into the door with a step that ends within millimetres of its plane.
TEST(ParticleLink, FarFromTheOriginAParticleWhoseStepEndsAtADoorCrossesItOnce)
{
    constexpr float flown = 2.0f;
    constexpr int kShots = 80;
    for (const far_places::Facing& facing : far_places::Facings())
        for (const float metres : { 0.0f, 200.0f, 4000.0f, 8000.0f })
        {
            const Vec3d roomDoor = far_places::PlaceOut(metres, 2);
            const ResolvedLink door =
                MakeResolvedLink(kDoor, Transform3f{ roomDoor, facing.RoomRotation, Vec3d::One() },
                                 Transform3f{ far_places::HallDoorBeside(-roomDoor), facing.HallRotation, Vec3d::One() });
            const Vec3d into = facing.RoomRotation.RotateVector(Vec3d::Backward());
            for (int shot = 0; shot < kShots; ++shot)
            {
                const float past = 0.004f * (static_cast<float>(shot) / kShots - 0.5f);
                ParticleTestContent content;
                (void)content.Emit(content.Add("asset://shot.sdata", Shot(flown / 0.5f)), roomDoor - into * (flown - past), 1,
                                   into);
                std::uint32_t crossings = 0;
                for (int step = 0; step < 3; ++step)
                {
                    content.Runtime.Update(content.Effects, 0.5, Through(door));
                    crossings += content.Runtime.LastUpdate().Crossings;
                }
                EXPECT_EQ(crossings, 1u) << facing.Name << ", " << metres << " m out, ending " << past << " m past";
            }
        }
}

TEST(ParticleLink, ALinkNoParticleReachesChangesNothing)
{
    const ResolvedLink far =
        MakeResolvedLink(kDoor, At(Vec3d(500.0f, 1.0f, 0.0f)), At(Vec3d(540.0f, 1.0f, 0.0f), 90.0f));
    const ResolvedLink none[] = { far };
    JobSystem jobs(3);
    EXPECT_TRUE(PlayedThrough(none, &jobs, 100).Bytes.BitwiseEqual(PlayedThrough({}, &jobs, 100).Bytes));
    EXPECT_TRUE(PlayedThrough(none, nullptr, 30).Bytes.BitwiseEqual(PlayedThrough({}, nullptr, 30).Bytes));
}

// A step with no link active keeps no speeds: a particle already flying when a
// link becomes active is measured then, and crosses on its first step with it.
TEST(ParticleLink, AParticleFlyingBeforeALinkIsActiveCrossesOnItsFirstStepWithIt)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://shot.sdata", Shot(10.0f)), Vec3d(0.0f, 1.0f, -10.0f), 1,
                       Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.Update(content.Effects, 0.5, {});
    ASSERT_EQ(Particles(content).size(), 1u);
    content.Runtime.Update(content.Effects, 0.6, Through(door));
    EXPECT_EQ(content.Runtime.LastUpdate().Crossings, 1u);
    const std::vector<Particle> crossed = Particles(content);
    ASSERT_EQ(crossed.size(), 1u);
    ExpectNear(crossed[0].Position, door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 1.0f)), 1e-3f, "carried through");
}

// What crossed lives out its life where it went once the links are gone.
TEST(ParticleLink, ALinkedStateMovesOnWhenTheLinksGo)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const ParticleEffectHandle handle =
        content.Emit(content.Add("asset://shot.sdata", Shot(4.0f)), Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.Update(content.Effects, 0.5, Through(door));
    ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 1u);
    const Vec3d crossedAt = Particles(content)[0].Position;
    content.Runtime.Update(content.Effects, 0.25, {});
    const std::vector<Particle> moved = Particles(content);
    ASSERT_EQ(moved.size(), 1u);
    ExpectNear(moved[0].Position, crossedAt + Vec3d(-1.0f, 0.0f, 0.0f), 1e-4f, "flying -X out of B");
    for (int second = 0; second < 10; ++second)
        content.Runtime.Update(content.Effects, 1.0, {});
    EXPECT_FALSE(content.Runtime.Contains(handle)) << "its linked state retires with its last particle";
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
}

// The runtime holds linked states for as many instances as it holds: every one
// of a full runtime may cross at once, and an entry let go serves the next.
TEST(ParticleLink, EveryInstanceMayHoldLinkedStatesAtOnce)
{
    const ResolvedLink door = Door(Vec2d{ 4.0f, 4.0f });
    constexpr std::uint32_t kEffects = 3;
    ParticleTestContent content({ .Particles = 64, .BlockSize = 4, .Effects = kEffects, .SpawnRequests = 4 });
    const DataAssetHandle shot = content.Add("asset://shot.sdata", Shot(4.0f));
    for (int round = 0; round < 2; ++round)
    {
        std::vector<ParticleEffectHandle> handles;
        for (std::uint32_t index = 0; index < kEffects; ++index)
            handles.push_back(content.Emit(shot, Vec3d(static_cast<float>(index) - 1.0f, 1.0f, -1.0f), index + 1,
                                           Vec3d(0.0f, 0.0f, 1.0f)));
        content.Runtime.Update(content.Effects, 0.5, Through(door));
        EXPECT_EQ(content.Runtime.LastUpdate().Crossings, kEffects) << "round " << round;
        EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 0u) << "round " << round;
        for (const ParticleEffectHandle handle : handles)
            EXPECT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), 1u) << "round " << round;
        for (int second = 0; second < 10; ++second)
            content.Runtime.Update(content.Effects, 1.0, Through(door));
        EXPECT_EQ(content.Runtime.ActiveEffects(), 0u) << "round " << round;
    }
}

// A crossing needing a block the pool has run out of expires at the aperture, counted as a refused
// particle, and what fitted is held.
TEST(ParticleLink, AParticleRefusedAtTheApertureForWantOfABlockExpiresThere)
{
    const ResolvedLink door = Door(Vec2d{ 4.0f, 4.0f });
    ParticleTestContent content({ .Particles = 12, .BlockSize = 4, .Effects = 4, .SpawnRequests = 4 });
    const DataAssetHandle burst = content.Add("asset://burst.sdata", R"({ "emitters": [ { "max_particles": 16,
        "bursts": [ { "count": 6 } ], "lifetime": [10, 10], "shape": "cone", "angle": 0, "speed": [4, 4] } ] })");
    const ParticleEffectHandle handle = content.Emit(burst, Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    ASSERT_EQ(content.Runtime.Blocks().HeldBlocks(), 2u);
    ASSERT_EQ(content.Runtime.Blocks().FreeBlocks(), 1u);
    content.Runtime.Update(content.Effects, 0.5, Through(door));
    const ParticleUpdateStats& stats = content.Runtime.LastUpdate();
    EXPECT_EQ(stats.Crossings, 4u) << "the block left holds four";
    EXPECT_EQ(stats.RefusedParticles, 2u);
    EXPECT_EQ(stats.RefusedCrossings, 0u) << "the linked state limit was not the cause";
    EXPECT_EQ(stats.Expired, 2u);
    EXPECT_EQ(content.Runtime.LiveParticles(), 4u);
    ExpectBlocksHeldExactly(content, handle);
}

// A ribbon's strip is broken where its particles cross: the far chain starts a strip of its own and
// no segment joins a particle on one side to one on the other.
TEST(ParticleLink, ARibbonStripBreaksAtTheAperture)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle ribbon = content.Add("asset://ribbon.sdata", R"({ "emitters": [ { "render": "ribbon",
        "max_particles": 64, "rate": 40, "duration": 1000, "lifetime": [10, 10], "shape": "cone", "angle": 0,
        "speed": [0.5, 6], "size": [0.2, 0.2] } ] })");
    const ParticleEffectHandle handle = content.Emit(ribbon, Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    content.Runtime.Update(content.Effects, 0.5, Through(door));
    const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
    const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
    ASSERT_EQ(states.size(), 1u);
    const std::uint32_t crossed = states[0].State.Count;
    ASSERT_GE(crossed, 2u);
    ASSERT_GE(instance.Emitters[0].Count, 2u) << "some stay on the near side";

    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    std::vector<std::uint8_t> starts;
    content.Runtime.ForEachRun(states[0].State, [&](std::size_t first, std::uint32_t count) {
        starts.insert(starts.end(), columns.StartsStrip + first, columns.StartsStrip + first + count);
    });
    ASSERT_EQ(starts.size(), crossed);
    EXPECT_NE(starts[0], 0u) << "the first particle across starts a strip";
    EXPECT_EQ(std::ranges::count_if(starts, [](std::uint8_t start) { return start != 0; }), 1)
        << "the rest continue it";

    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(Vec3d(20.0f, 1.0f, 300.0f), Vec3d(20.0f, 1.0f, 0.0f)),
                      nullptr, 1000, frame);
    ASSERT_EQ(frame.EmittersVisible, 2u) << "both sides are in view";
    const auto segments = ribbon_stream::Segments(frame);
    EXPECT_FALSE(segments.empty());
    EXPECT_TRUE(std::ranges::none_of(segments, [](const std::array<Vec3d, 2>& segment) {
        return (segment[0].X < 20.0f) != (segment[1].X < 20.0f);
    })) << "nothing is drawn across the link";
    EXPECT_GE(std::ranges::count_if(segments, [](const std::array<Vec3d, 2>& segment) { return segment[0].X > 20.0f; }), 1)
        << "the far side's strip is drawn";
}

namespace
{
// Four emitters spraying at the door from in front of it, a second link far from them, and the
// anchor of the instance carried through the second.
struct AnchorAtTheLimit
{
    ResolvedLink First = ::Door(Vec2d{ 4.0f, 4.0f });
    ResolvedLink Second = MakeResolvedLink(LinkId{ 0xd2 }, At(Vec3d(100.0f, 1.0f, 0.0f), 90.0f),
                                           At(Vec3d(140.0f, 1.0f, 0.0f), 270.0f));
    std::array<ResolvedLink, 2> Links{ First, Second };
    ParticleTestContent Content;
    ParticleEffectHandle Handle;

    AnchorAtTheLimit()
    {
        const DataAssetHandle spray = Content.Add("asset://spray.sdata", Shot(4.0f, R"("rate": 40, "duration": 1000)", 4));
        Handle = Content.Hold(spray, Vec3d(0.0f, 1.0f, -1.0f));
    }

    ParticleEnvironment Environment() const { return { .Links = Links }; }
    void Step(Vec3d at, std::uint32_t serial, double seconds)
    {
        Frame(Content, Handle, at, serial, seconds, Environment(), kAimedAlongZ);
    }
};
} // namespace

// An anchor carried through a link needs a linked state on the near side for each emitter; with
// none left to give, its path is not laid and it jumps, counted.
TEST(ParticleLink, AnAnchorPathThatWouldNeedMoreThanTheLinkedStateLimitJumpsAndIsCounted)
{
    AnchorAtTheLimit fixture;
    ParticleTestContent& content = fixture.Content;
    fixture.Step(Vec3d(0.0f, 1.0f, -1.0f), 0, 0.5);
    ASSERT_GE(content.Runtime.LastUpdate().Crossings, 4u);
    const ParticleEffectInstance& instance = *content.Runtime.Find(fixture.Handle);
    ASSERT_EQ(content.Runtime.LinkedStatesOf(instance).size(), kMaxLinkedParticleStates);
    for (std::uint32_t emitter = 0; emitter < 4; ++emitter)
        ASSERT_GT(instance.Emitters[emitter].Count, 0u) << "each still holds what has not crossed";

    fixture.Step(Vec3d(99.5f, 1.0f, 0.0f), 1, 0.1);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 0u) << "a teleport asks for no path";
    content.Runtime.NoteRelocation(fixture.Handle, 2, fixture.Second.AToB);
    fixture.Step(fixture.Second.AToB.TransformPoint(Vec3d(100.5f, 1.0f, 0.0f)), 2, 0.1);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 1u);
    EXPECT_EQ(instance.Path, ParticleStepPath::Straight) << "it jumped";
    const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
    ASSERT_EQ(states.size(), kMaxLinkedParticleStates) << "what is held is not disturbed";
    for (const ParticleLinkedState& state : states)
        EXPECT_EQ(state.Link, kDoor);
}

// The anchor back through the link it crossed: the particles it left on the near side are its
// emitter's own again, and what went with it become the linked state.
TEST(ParticleLink, AnAnchorCrossingBackSwapsItsLinkedStateBackIntoTheEmittersOwn)
{
    const ResolvedLink door = Door();
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [ { "max_particles": 256,
        "per_metre": 20, "lifetime": [10, 10], "speed": [0, 0] } ] })");
    const ParticleEffectHandle handle = content.Hold(trail, Vec3d(0.0f, 1.0f, -0.98f));
    const ParticleEnvironment environment{ .Links = std::span<const ResolvedLink>(&door, 1) };
    Frame(content, handle, Vec3d(0.0f, 1.0f, -0.5f), 0, 0.1, environment);
    content.Runtime.NoteRelocation(handle, 1, door.AToB);
    Frame(content, handle, door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 0.5f)), 1, 0.1, environment);
    const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
    ASSERT_EQ(content.Runtime.LinkedStatesOf(instance).size(), 1u);
    ASSERT_EQ(content.Runtime.LinkedStatesOf(instance)[0].Entered, DockSide::B);
    const auto isNear = [](const Vec3d& position) { return position.X < 20.0f; };
    ASSERT_TRUE(std::ranges::none_of(PositionsIn(content, instance.Emitters[0]), isNear)) << "its own are on the far side";
    ASSERT_TRUE(std::ranges::all_of(PositionsIn(content, content.Runtime.LinkedStatesOf(instance)[0].State), isNear));

    content.Runtime.NoteRelocation(handle, 2, door.BToA);
    Frame(content, handle, door.BToA.TransformPoint(Vec3d(40.5f, 1.0f, 0.0f)), 2, 0.1, environment);
    const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
    ASSERT_EQ(states.size(), 1u);
    EXPECT_EQ(states[0].Entered, DockSide::A) << "what it left is behind A's far side again";
    EXPECT_FALSE(PositionsIn(content, instance.Emitters[0]).empty());
    EXPECT_TRUE(std::ranges::all_of(PositionsIn(content, instance.Emitters[0]), isNear)) << "the near side's are its own";
    EXPECT_FALSE(PositionsIn(content, states[0].State).empty());
    EXPECT_TRUE(std::ranges::none_of(PositionsIn(content, states[0].State), isNear));
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 0u);
}

// A relocation noted for an instance that ended is not applied to the one that takes its slot.
TEST(ParticleLink, ARelocationNotedForAnEndedInstanceIsNotTakenByTheOneInItsSlot)
{
    const ResolvedLink door = Door();
    ParticleTestContent content({ .Particles = 4096, .BlockSize = 32, .Effects = 1, .SpawnRequests = 2 });
    const DataAssetHandle trail = content.Add("asset://trail.sdata", R"({ "emitters": [ { "max_particles": 256,
        "per_metre": 20, "lifetime": [10, 10], "speed": [0, 0] } ] })");
    const ParticleEffectHandle ended = content.Hold(trail, Vec3d(0.0f, 1.0f, -0.98f));
    content.Runtime.NoteRelocation(ended, 1, door.AToB);
    content.Runtime.End(ended, ParticleEndPolicy::Destroy);
    ASSERT_FALSE(content.Runtime.Contains(ended));

    ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = trail, .Seed = 2, .Kind = ParticleInstanceKind::Held,
                                          .Anchor = { .Entity = ParticleTestContent::AnchorFor(ParticleInstanceKind::Held, 2) } }));
    content.Runtime.Admit(content.Effects);
    const ParticleEffectHandle taker = content.Runtime.Started().back();
    ASSERT_EQ(taker.Index, ended.Index) << "it holds the slot";
    ASSERT_NE(taker.Generation, ended.Generation);
    content.Runtime.Place(taker, ParticleTestContent::FrameAt(Vec3d(0.0f, 1.0f, -0.5f)), 0);
    content.Runtime.Admit(content.Effects);
    content.Runtime.Place(taker, ParticleTestContent::FrameAt(door.AToB.TransformPoint(Vec3d(0.0f, 1.0f, 0.5f))), 1);
    content.Runtime.Advance(content.Effects, 0.1, Through(door));
    EXPECT_TRUE(content.Runtime.LinkedStatesOf(*content.Runtime.Find(taker)).empty()) << "it jumped";
    EXPECT_EQ(content.Runtime.Find(taker)->Path, ParticleStepPath::Straight);
}
