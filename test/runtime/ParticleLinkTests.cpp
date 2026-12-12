// World-space particles through a link: the exact split at the crossing, the
// linked states that hold what crossed, their limit, the way back, a trail laid
// through a link by its emitter, collision at a flush aperture, and the step's
// equivalence across workers (docs/particles/runtime.md, "Through a link").

#include "LinkedZonesFixture.h"
#include "ParticleTestContent.h"

#include <jobs/JobSystem.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <format>
#include <span>
#include <string>
#include <vector>

using namespace linked_zones;

namespace
{
constexpr LinkId kDoor{ 0xd1 };

// A faces -Z at the origin, B faces -X 40 m along: a particle flying +Z through A
// comes out of B flying -X.
ResolvedLink Door(Vec2d half = Vec2d{ 1.0f, 2.0f }, std::uint32_t directions = DockDirectionBoth)
{
    return MakeResolvedLink(kDoor, At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f), half, directions);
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
// A room whose door is set flat on its wall, and a hall whose door is set flat on
// its own, resolved and given local collision sets as a running world does.
class ParticleThroughFlushWallTest : public ::testing::Test
{
protected:
    static constexpr ZoneId kRoom{ 0x91 };
    static constexpr ZoneId kHall{ 0x92 };
    static constexpr PersistentEntityId kRoomAperture{ 0x30 };
    static constexpr PersistentEntityId kHallAperture{ 0x40 };

    void SetUp() override
    {
        Physics.SetShapeCache(&Shapes);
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

    void Box(const Vec3d& centre, const Vec3d& half)
    {
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(body);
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
    PhysicsWorld Physics;
    CollisionShapeCache Shapes;
    PhysicsQueries Queries{ Physics };
    LocalCollisionSets Sets{ Physics, Shapes };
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

namespace
{
// Wandering smoke away from any aperture, and a wandering spray through the door,
// played with every column and bound kept.
ParticleStateBytes PlayedThrough(std::span<const ResolvedLink> links, JobSystem* jobs, int frames,
                                 std::uint32_t* crossings = nullptr)
{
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
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = Vec3d(-30.0f, 0.0f, -30.0f), .Seed = 11 });
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = Vec3d(30.0f, 0.0f, -30.0f), .Seed = 12 });
    (void)content.Runtime.Enqueue({ .Effect = smoke, .Point = Vec3d(0.0f, 0.0f, -60.0f), .Seed = 13 });
    (void)content.Runtime.Enqueue(
        { .Effect = doorway, .Point = Vec3d(0.0f, 1.0f, -1.5f), .Normal = Vec3d(0.0f, 0.0f, 1.0f), .Seed = 14 });
    std::uint32_t crossed = 0;
    for (int frame = 0; frame < frames; ++frame)
    {
        content.Runtime.Update(content.Effects, 1.0 / 60.0 + 0.0013 * (frame % 3),
                               { .Wind = Vec3d(0.5f, 0.0f, 0.2f), .Jobs = jobs, .Links = links });
        crossed += content.Runtime.LastUpdate().Crossings;
    }
    if (crossings != nullptr)
        *crossings = crossed;
    return content.StateBytes();
}
} // namespace

TEST(ParticleLink, ParticlesThroughALinkMatchTheSerialStepAcrossWorkers)
{
    const ResolvedLink door = Door();
    std::uint32_t crossings = 0;
    const ParticleStateBytes serial = PlayedThrough(std::span<const ResolvedLink>(&door, 1), nullptr, 100, &crossings);
    ASSERT_GT(crossings, 1000u);
    ASSERT_GE(serial.Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to move across workers";
    for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
    {
        JobSystem jobs(workers);
        EXPECT_TRUE(PlayedThrough(std::span<const ResolvedLink>(&door, 1), &jobs, 100).BitwiseEqual(serial))
            << workers << " workers";
    }
}

TEST(ParticleLink, ALinkNoParticleReachesChangesNothing)
{
    const ResolvedLink far =
        MakeResolvedLink(kDoor, At(Vec3d(500.0f, 1.0f, 0.0f)), At(Vec3d(540.0f, 1.0f, 0.0f), 90.0f));
    const ResolvedLink none[] = { far };
    JobSystem jobs(3);
    EXPECT_TRUE(PlayedThrough(none, &jobs, 100).BitwiseEqual(PlayedThrough({}, &jobs, 100)));
    EXPECT_TRUE(PlayedThrough(none, nullptr, 30).BitwiseEqual(PlayedThrough({}, nullptr, 30)));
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
