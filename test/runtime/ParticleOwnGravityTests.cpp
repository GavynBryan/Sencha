// Particles fall the way what gives them off falls. A link that carries gravity turns that for the ones that go
// through it, and one that preserves gravity leaves it (docs/particles/runtime.md, "Which way they fall").

#include "../support/LinkedZonesFixture.h"
#include "../support/TurnedUps.h"
#include "AttachmentFixture.h"
#include "BoltThroughLink.h"
#include "GravityFrameChecks.h"
#include "ParticleTestContent.h"

#include <jobs/JobSystem.h>
#include <math/OctahedralVector.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <particles/ParticleAnchoring.h>
#include <particles/ParticleBounds.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <render/extract/ParticleExtraction.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformHistory.h>
#include <zone/CrossingAdmission.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace linked_zones;

namespace
{
constexpr LinkId kDoor{ 0xd1 };
constexpr float kPull = WorldGravity{}.Strength;
// Metres and metres per second, over a few seconds and a few tens of metres.
constexpr float kRounding = 1.0e-3f;

Vec3d DownOf(const GravityFrame& gravityFrame) { return -UpOf(gravityFrame); }

std::vector<TurnedUp> EveryGround()
{
    std::vector<TurnedUp> grounds = TurnsOntoAnything();
    grounds.push_back({ "on the floor", Quatf::Identity() });
    return grounds;
}

struct Particle
{
    Vec3d Position;
    Vec3d Velocity;
    float Age = 0.0f;
    ::GravityFrame GravityFrame;
};

std::vector<Particle> Particles(const ParticleTestContent& content)
{
    std::vector<Particle> out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView& view, std::size_t i) {
        out.push_back({ Vec3d(columns.PositionX[i], columns.PositionY[i], columns.PositionZ[i]),
                        Vec3d(columns.VelocityX[i], columns.VelocityY[i], columns.VelocityZ[i]), columns.Age[i],
                        view.GravityFrame });
    });
    return out;
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float tolerance = kRounding)
{
    EXPECT_LT((actual - expected).Magnitude(), tolerance) << actual << " and not " << expected;
}

// One given off at rest has gained nothing but its fall, down its own state's way.
void ExpectOnlyFallen(const Particle& particle)
{
    ExpectNear(particle.Velocity, DownOf(particle.GravityFrame) * (kPull * particle.Age));
}

ParticleEmitterFrame FrameAt(const Vec3d& at, const GravityFrame& gravityFrame, const Quatf& turn = Quatf::Identity())
{
    ParticleEmitterFrame frame = ParticleTestContent::FrameAt(at, turn);
    frame.GravityFrame = gravityFrame;
    return frame;
}

void PlayFrame(ParticleTestContent& content, ParticleEffectHandle handle, const ParticleEmitterFrame& at,
               std::uint32_t serial, double seconds, const ParticleEnvironment& environment = {})
{
    content.Runtime.Admit(content.Effects);
    content.Runtime.Place(handle, at, serial);
    content.Runtime.Advance(content.Effects, seconds, environment);
}

ParticleEffectHandle Emit(ParticleTestContent& content, std::string_view emitters, const Vec3d& at,
                          const Vec3d& normal, const GravityFrame& gravityFrame)
{
    const DataAssetHandle effect =
        content.Add("asset://fx/emitted.sdata", std::format(R"({{ "emitters": [ {} ] }})", emitters));
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Point = at, .Normal = normal, .Seed = 5, .GravityFrame = gravityFrame }));
    content.Runtime.Update(content.Effects, 0.0);
    return content.Runtime.Started().front();
}

ParticleEnvironment Through(const ResolvedLink& link) { return { .Links = std::span<const ResolvedLink>(&link, 1) }; }

// An opening standing on the ground of a room and one on that of a hall 40 m off, a link between them.
struct Doorway
{
    Transform3f RoomDoor;
    Transform3f HallDoor;
    ResolvedLink Link;

    Doorway(const Quatf& room, const Quatf& hall, LinkGravity gravity, Vec2d half = Vec2d{ 3.0f, 3.0f })
        : RoomDoor{ Vec3d(0.0f, 1.0f, 0.0f), StoredFrameOf(room), Vec3d::One() }
        , HallDoor{ Vec3d(40.0f, 1.0f, 0.0f), StoredFrameOf(hall), Vec3d::One() }
        , Link(MakeResolvedLink(kDoor, RoomDoor, HallDoor, half))
    {
        Link.Gravity = gravity;
    }

    [[nodiscard]] const Transform3f& Door(DockSide side) const { return side == DockSide::A ? RoomDoor : HallDoor; }
    // Metres into the opening at `side`, negative in front of it.
    [[nodiscard]] Vec3d Along(DockSide side, float metres) const
    {
        return Door(side).TransformPoint(Vec3d(0.0f, 0.0f, metres));
    }
    [[nodiscard]] Vec3d Into(DockSide side) const { return Door(side).Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)); }
};

constexpr std::string_view kPellet = R"({ "max_particles": 4, "bursts": [ { "count": 1 } ], "lifetime": [30, 30],
    "shape": "cone", "angle": 0, "speed": [4, 4], "gravity": 1 })";
// At rest where it is given off, at a steady rate.
constexpr std::string_view kDrops = R"({ "max_particles": 2048, "rate": 100, "duration": 1000, "lifetime": [30, 30],
    "speed": [0, 0], "gravity": 1 })";

struct Passing
{
    std::string Name;
    Quatf Room;
    Quatf Hall;
    LinkGravity Gravity;
    DockSide Entered;
};

std::vector<Passing> EveryPassing()
{
    std::vector<Passing> passings;
    for (const TurnedUp& hall : EveryGround())
        for (const TurnedUp& room : { TurnedUp{ "from the floor", Quatf::Identity() }, TurnsOntoWallsAndCeiling()[2] })
            for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
                for (const DockSide entered : { DockSide::A, DockSide::B })
                    passings.push_back({ room.Name + " " + hall.Name
                                             + (gravity == LinkGravity::Carried ? ", carried" : ", preserved")
                                             + (entered == DockSide::A ? "" : ", backwards"),
                                         room.Rotation, hall.Rotation, gravity, entered });
    return passings;
}

GravityFrame GroundAt(const Passing& passing, DockSide side)
{
    return GravityFrameTurnedBy(side == DockSide::A ? passing.Room : passing.Hall);
}
} // namespace

TEST(ParticleOwnGravity, GivenOffOnAWallOrTheCeilingTheyAreTheFloorsTurned)
{
    constexpr std::string_view fountain = R"({ "max_particles": 64, "bursts": [ { "count": 20 } ], "lifetime": [30, 30],
        "shape": "cone", "angle": 0, "speed": [2, 9], "gravity": 0.7, "drag": 0.3 })";
    const auto played = [&](const GravityFrame& gravityFrame) {
        ParticleTestContent content;
        (void)Emit(content, fountain, Vec3d::Zero(), FrameToWorld(gravityFrame, Vec3d(0.3f, 0.8f, 0.2f)), gravityFrame);
        for (int frame = 0; frame < 90; ++frame)
            content.Runtime.Update(content.Effects, 1.0 / 60.0);
        return Particles(content);
    };
    const std::vector<Particle> floor = played({});
    ASSERT_EQ(floor.size(), 20u);
    for (const TurnedUp& ground : TurnsOntoAnything())
    {
        SCOPED_TRACE(ground.Name);
        const GravityFrame gravityFrame = GravityFrameTurnedBy(ground.Rotation);
        const std::vector<Particle> turned = played(gravityFrame);
        ASSERT_EQ(turned.size(), floor.size());
        for (std::size_t i = 0; i < floor.size(); ++i)
        {
            ExpectNear(turned[i].Position, FrameToWorld(gravityFrame, floor[i].Position));
            ExpectNear(turned[i].Velocity, FrameToWorld(gravityFrame, floor[i].Velocity));
        }
    }
}

TEST(ParticleOwnGravity, WindAndAuthoredAccelerationStayTheWorlds)
{
    constexpr std::string_view leaf = R"({ "max_particles": 64, "rate": 60, "duration": 1000, "lifetime": [2, 3],
        "shape": "cone", "angle": 30, "speed": [1, 2], "gravity": 0, "acceleration": [0.7, 1.3, -0.4], "drag": 0.6,
        "wind": 1 })";
    const auto played = [&](const GravityFrame& gravityFrame) {
        ParticleTestContent content;
        (void)Emit(content, leaf, Vec3d::Zero(), Vec3d::Up(), gravityFrame);
        for (int frame = 0; frame < 60; ++frame)
            content.Runtime.Update(content.Effects, 1.0 / 60.0, { .Wind = Vec3d(1.5f, 0.25f, -0.5f) });
        return content.StateBytes();
    };
    const ParticleStateBytes floor = played({});
    for (const TurnedUp& ground : TurnsOntoAnything())
        EXPECT_TRUE(played(GravityFrameTurnedBy(ground.Rotation)).BitwiseEqual(floor)) << ground.Name;
}

TEST(ParticleOwnGravity, TurnedOnlyAboutTheWorldsUpChangesNoBit)
{
    const auto played = [&](const GravityFrame& gravityFrame) {
        ParticleTestContent content;
        (void)Emit(content, std::format("{}, {}", kPellet, kDrops), Vec3d::Zero(), Vec3d::Zero(), gravityFrame);
        for (int frame = 0; frame < 60; ++frame)
            content.Runtime.Update(content.Effects, 1.0 / 60.0);
        return content.StateBytes();
    };
    EXPECT_TRUE(played(GravityFrameTurnedBy(TurnedByDegrees(0.0f, 70.0f, 0.0f))).BitwiseEqual(played({})));
}

TEST(ParticleOwnGravity, WithNoNormalItFacesItsOwnUp)
{
    for (const TurnedUp& ground : EveryGround())
    {
        ParticleTestContent content;
        const ParticleEffectHandle handle =
            Emit(content, kPellet, Vec3d::Zero(), Vec3d::Zero(), GravityFrameTurnedBy(ground.Rotation));
        ExpectNear(content.Runtime.Find(handle)->Frame.Axis, UpOf(GravityFrameTurnedBy(ground.Rotation)));
    }
}

// Local-space particles are stored in the emitter's own axes, which need not be the ones its gravity turns.
TEST(ParticleOwnGravity, InLocalSpaceTheyFallTheWayTheEmitterDoesHoweverItIsHeld)
{
    const Quatf held = TurnedByDegrees(25.0f, 110.0f, -40.0f);
    for (const TurnedUp& ground : EveryGround())
    {
        SCOPED_TRACE(ground.Name);
        const GravityFrame gravityFrame = GravityFrameTurnedBy(ground.Rotation);
        ParticleTestContent content;
        const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
        const ParticleEffectHandle handle = content.Hold(drops, Vec3d::Zero(), 1, ParticleSimulationSpace::Local);
        for (int frame = 0; frame < 30; ++frame)
            PlayFrame(content, handle, FrameAt(Vec3d(1.0f, 2.0f, 3.0f), gravityFrame, held), 0, 1.0 / 60.0);
        const std::vector<Particle> drops30 = Particles(content);
        ASSERT_GT(drops30.size(), 40u);
        for (const Particle& particle : drops30)
        {
            ExpectNear(held.RotateVector(particle.Velocity), DownOf(gravityFrame) * (kPull * particle.Age));
            ExpectNear(held.RotateVector(particle.Position),
                       DownOf(gravityFrame) * (0.5f * kPull * particle.Age * particle.Age));
        }
    }
}

// Before the opening it falls its emitter's way. Past it, it falls the way the link leaves it, tick by tick.
TEST(ParticleOwnGravity, OneThatGoesThroughALinkFallsOnTheWayTheLinkLeavesIt)
{
    constexpr double kStep = 1.0 / 30.0;
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        const Doorway doorway(passing.Room, passing.Hall, passing.Gravity);
        const DockSide out = OtherSide(passing.Entered);
        const GravityFrame before = GroundAt(passing, passing.Entered);
        const GravityFrame past = passing.Gravity == LinkGravity::Carried ? GroundAt(passing, out) : before;
        ParticleTestContent content;
        const ParticleEffectHandle handle =
            Emit(content, kPellet, doorway.Along(passing.Entered, -1.0f), doorway.Into(passing.Entered), before);
        bool crossed = false;
        for (int step = 0; step < 15; ++step)
        {
            const Particle was = Particles(content).front();
            content.Runtime.Update(content.Effects, kStep, Through(doorway.Link));
            ASSERT_EQ(content.Runtime.LiveParticles(), 1u);
            const Particle is = Particles(content).front();
            const bool crossesNow = content.Runtime.LastUpdate().Crossings > 0;
            crossed = crossed || crossesNow;
            ExpectNear(UpOf(is.GravityFrame), UpOf(crossed ? past : before));
            const Vec3d gained = DownOf(before) * (kPull * static_cast<float>(kStep));
            if (!crossesNow)
                ExpectNear(is.Velocity, was.Velocity + (crossed ? DownOf(past) * (kPull * static_cast<float>(kStep)) : gained));
            else if (passing.Gravity == LinkGravity::Carried)
            {
                // The whole arc goes through, the step it crosses in included.
                const Transform3f& mapping = MappingFrom(doorway.Link, passing.Entered);
                ExpectNear(is.Velocity, mapping.Rotation.RotateVector(was.Velocity + gained));
                ExpectNear(is.Position, mapping.TransformPoint(was.Position + was.Velocity * static_cast<float>(kStep)
                                                               + gained * (0.5f * static_cast<float>(kStep))));
            }
        }
        ASSERT_TRUE(crossed);
        const std::span<const ParticleLinkedState> states =
            content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle));
        ASSERT_EQ(states.size(), 1u);
        EXPECT_TRUE(SameFrameBytes(states[0].GravityFrame, GravityFramePast(doorway.Link, passing.Entered, before)));
    }
}

TEST(ParticleOwnGravity, BackThroughTheSameLinkItIsAmongItsEmittersOwnAgain)
{
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        const Doorway doorway(passing.Room, passing.Hall, passing.Gravity, Vec2d{ 8.0f, 8.0f });
        // Pushed back into the opening it came out of.
        const Vec3d push = doorway.Into(OtherSide(passing.Entered)) * 8.0f;
        const std::string pushed = std::format(R"({{ "max_particles": 4, "bursts": [ {{ "count": 1 }} ],
            "lifetime": [30, 30], "shape": "cone", "angle": 0, "speed": [2, 2], "gravity": 0.05,
            "acceleration": [{}, {}, {}] }})", push.X, push.Y, push.Z);
        const GravityFrame before = GroundAt(passing, passing.Entered);
        ParticleTestContent content;
        const ParticleEffectHandle handle =
            Emit(content, pushed, doorway.Along(passing.Entered, -0.05f), doorway.Into(passing.Entered), before);
        int crossings = 0;
        for (int step = 0; step < 120 && crossings < 2; ++step)
        {
            content.Runtime.Update(content.Effects, 1.0 / 60.0, Through(doorway.Link));
            crossings += static_cast<int>(content.Runtime.LastUpdate().Crossings);
        }
        ASSERT_EQ(crossings, 2);
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        EXPECT_EQ(instance.Emitters[0].Count, 1u);
        EXPECT_TRUE(content.Runtime.LinkedStatesOf(instance).empty());
    }
}

// Its emitter was turned over while it was away, so it is not of its emitter's own any more.
TEST(ParticleOwnGravity, OneThatComesBackFallingAnotherWayThanItsEmittersOwnStaysApart)
{
    const Doorway doorway(Quatf::Identity(), Quatf::Identity(), LinkGravity::Preserved, Vec2d{ 8.0f, 8.0f });
    const Vec3d push = doorway.Into(DockSide::B) * 8.0f;
    ParticleTestContent content;
    const DataAssetHandle pushed = content.Add("asset://fx/pushed.sdata", std::format(R"({{ "emitters": [ {{
        "bursts": [ {{ "count": 1 }} ], "lifetime": [30, 30], "shape": "cone", "angle": 0, "speed": [2, 2],
        "gravity": 0.05, "acceleration": [{}, {}, {}] }} ] }})", push.X, push.Y, push.Z));
    const Quatf aimed = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    const Vec3d at = doorway.Along(DockSide::A, -0.05f);
    ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = pushed, .Seed = 1, .Kind = ParticleInstanceKind::Held,
                                          .Anchor = { .Entity = EntityId{ 1, 1 } } }));
    content.Runtime.Admit(content.Effects);
    const ParticleEffectHandle handle = content.Runtime.Started().front();
    content.Runtime.Place(handle, FrameAt(at, {}, aimed), 0);
    content.Runtime.Advance(content.Effects, 0.0, Through(doorway.Link));
    GravityFrame gravityFrame;
    int crossings = 0;
    for (int step = 0; step < 120 && crossings < 2; ++step)
    {
        PlayFrame(content, handle, FrameAt(at, gravityFrame, aimed), 0, 1.0 / 60.0, Through(doorway.Link));
        crossings += static_cast<int>(content.Runtime.LastUpdate().Crossings);
        if (crossings == 1)
            gravityFrame = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    }
    ASSERT_EQ(crossings, 2);
    EXPECT_EQ(content.Runtime.Find(handle)->Emitters[0].Count, 0u);
    const std::vector<Particle> back = Particles(content);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_TRUE(FallsAsTheWorldDoes(back[0].GravityFrame));
}

// The emitter itself goes through and comes back. What it gave off falls on as it did on the side it was given off,
// what it gives off in the step it crosses in included, on either side of the opening.
TEST(ParticleOwnGravity, WhatAnEmitterLeavesBehindAtALinkFallsOnAsItDid)
{
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        Doorway doorway(passing.Room, passing.Hall, passing.Gravity);
        // An anchor's path is found through a link that lets no particle in, so none falls back through it.
        doorway.Link.Directions = 0;
        const DockSide out = OtherSide(passing.Entered);
        const GravityFrame before = GroundAt(passing, passing.Entered);
        const GravityFrame past = GravityFramePast(doorway.Link, passing.Entered, before);
        ParticleTestContent content;
        const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
        const ParticleEffectHandle handle = content.Hold(drops, doorway.Along(passing.Entered, -1.0f));
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        const auto play = [&](DockSide side, float along, const GravityFrame& gravityFrame, std::uint32_t serial) {
            PlayFrame(content, handle, FrameAt(doorway.Along(side, along), gravityFrame), serial, 0.1, Through(doorway.Link));
            EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 0u);
            int fallTheOldWay = 0;
            for (const Particle& particle : Particles(content))
            {
                ExpectOnlyFallen(particle);
                const bool besideTheEntry = (particle.Position - doorway.Along(passing.Entered, 0.0f)).Magnitude() < 20.0f;
                ExpectNear(UpOf(particle.GravityFrame), UpOf(besideTheEntry ? before : past));
                fallTheOldWay += besideTheEntry ? 1 : 0;
            }
            return fallTheOldWay;
        };
        play(passing.Entered, -0.6f, before, 0);
        const int given = play(passing.Entered, -0.5f, before, 0);

        content.Runtime.NoteRelocation(handle, 1, MappingFrom(doorway.Link, passing.Entered));
        EXPECT_EQ(play(out, -0.55f, past, 1), given + 4) << "0.5 of the 1.05 m it goes are short of the opening";
        play(out, -0.6f, past, 1);
        ASSERT_EQ(content.Runtime.LinkedStatesOf(instance).size(), 1u);
        EXPECT_TRUE(SameFrameBytes(content.Runtime.LinkedStatesOf(instance)[0].GravityFrame, before));

        content.Runtime.NoteRelocation(handle, 2, MappingFrom(doorway.Link, out));
        const GravityFrame home = GravityFramePast(doorway.Link, out, past);
        play(passing.Entered, -0.4f, home, 2);
        ASSERT_EQ(content.Runtime.LinkedStatesOf(instance).size(), 1u) << "those it left first are its own again";
        ExpectNear(UpOf(content.Runtime.LinkedStatesOf(instance)[0].GravityFrame), UpOf(past));
        EXPECT_GT(instance.Emitters[0].Count, static_cast<std::uint32_t>(given));
    }
}

// Some went through before their emitter's gravity turned, and some after: two states at one opening.
TEST(ParticleOwnGravity, TwoWaysOfFallingAtOneOpeningAreNotMixedAndTheFifthIsRefused)
{
    for (const LinkGravity link : { LinkGravity::Preserved, LinkGravity::Carried })
    {
        const Doorway doorway(Quatf::Identity(), TurnedByDegrees(0.0f, 0.0f, 90.0f), link, Vec2d{ 6.0f, 6.0f });
        ParticleTestContent content;
        const DataAssetHandle spray = content.Add("asset://fx/spray.sdata", R"({ "emitters": [ { "max_particles": 512,
            "rate": 60, "duration": 1000, "lifetime": [30, 30], "shape": "cone", "angle": 0, "speed": [10, 10],
            "gravity": 1 } ] })");
        const Vec3d at = doorway.Along(DockSide::A, -0.5f);
        const Quatf aimed = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
        const ParticleEffectHandle handle = content.Hold(spray, at);
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);

        std::vector<GravityFrame> grounds;
        for (const TurnedUp& ground : TurnsOntoWallsAndCeiling())
            grounds.push_back(GravityFrameTurnedBy(ground.Rotation));
        std::uint32_t refused = 0;
        for (std::size_t turned = 0; turned < grounds.size(); ++turned)
        {
            for (int frame = 0; frame < 12; ++frame)
            {
                PlayFrame(content, handle, FrameAt(at, grounds[turned], aimed), 0, 1.0 / 60.0, Through(doorway.Link));
                refused += content.Runtime.LastUpdate().RefusedCrossings;
            }
            const std::span<const ParticleLinkedState> states = content.Runtime.LinkedStatesOf(instance);
            ASSERT_EQ(states.size(), std::min<std::size_t>(turned + 1, kMaxLinkedParticleStates));
            for (std::size_t index = 0; index < states.size(); ++index)
            {
                EXPECT_EQ(states[index].Link, kDoor);
                EXPECT_EQ(states[index].Entered, DockSide::A);
                EXPECT_TRUE(SameFrameBytes(states[index].GravityFrame, GravityFramePast(doorway.Link, DockSide::A, grounds[index])));
                EXPECT_GT(states[index].State.Count, 0u) << "what is held is not disturbed";
            }
            EXPECT_EQ(refused > 0, turned >= kMaxLinkedParticleStates) << turned;
        }
    }
}

// A teleport, a return to a start, or a crossing another machine made: no path leads there through a link.
TEST(ParticleOwnGravity, WhatAnEmitterLeavesAtAJumpFallsOnAsItDidWhileThereIsRoom)
{
    const std::vector<TurnedUp> grounds = TurnsOntoWallsAndCeiling();
    ParticleTestContent content;
    const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
    const ParticleEffectHandle handle = content.Hold(drops, Vec3d::Zero());
    GravityFrame gravityFrame;
    for (std::uint32_t jumps = 0; jumps <= kMaxLinkedParticleStates; ++jumps)
    {
        PlayFrame(content, handle, FrameAt(Vec3d(100.0f * jumps, 0.0f, 0.0f), gravityFrame), jumps, 0.1);
        PlayFrame(content, handle, FrameAt(Vec3d(100.0f * jumps, 0.0f, 0.0f), gravityFrame), jumps, 0.1);
        EXPECT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), jumps);
        for (const Particle& particle : Particles(content))
            ExpectOnlyFallen(particle);
        gravityFrame = GravityFrameTurnedBy(grounds[jumps].Rotation);
    }

    const std::uint32_t held = content.Runtime.Find(handle)->Emitters[0].Count;
    const std::vector<Particle> before = Particles(content);
    PlayFrame(content, handle, FrameAt(Vec3d(900.0f, 0.0f, 0.0f), gravityFrame), 9, 0.1);
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 1u);
    EXPECT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), kMaxLinkedParticleStates);
    const std::vector<Particle> after = Particles(content);
    for (std::uint32_t i = 0; i < held; ++i)
        ExpectNear(after[i].Velocity, before[i].Velocity + DownOf(gravityFrame) * (kPull * 0.1f));
}

// The states its path through the link lacks are the ones it then lacks for what it leaves behind.
TEST(ParticleOwnGravity, AnEmitterRefusedAPathThroughALinkIsCountedOnce)
{
    Doorway doorway(Quatf::Identity(), TurnedByDegrees(180.0f, 0.0f, 0.0f), LinkGravity::Carried);
    doorway.Link.Directions = 0;
    const std::vector<TurnedUp> grounds = TurnsOntoWallsAndCeiling();
    ParticleTestContent content;
    const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
    const Vec3d atTheDoor = doorway.Along(DockSide::A, -0.5f);
    const ParticleEffectHandle handle = content.Hold(drops, atTheDoor);
    GravityFrame gravityFrame;
    for (std::uint32_t jumps = 0; jumps <= kMaxLinkedParticleStates; ++jumps)
    {
        if (jumps > 0)
            gravityFrame = GravityFrameTurnedBy(grounds[jumps - 1].Rotation);
        PlayFrame(content, handle, FrameAt(atTheDoor, gravityFrame), jumps, 0.1, Through(doorway.Link));
        PlayFrame(content, handle, FrameAt(atTheDoor, gravityFrame), jumps, 0.1, Through(doorway.Link));
    }
    const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
    ASSERT_EQ(content.Runtime.LinkedStatesOf(instance).size(), kMaxLinkedParticleStates);
    ASSERT_GT(instance.Emitters[0].Count, 0u);

    constexpr std::uint32_t kCrossed = kMaxLinkedParticleStates + 1;
    content.Runtime.NoteRelocation(handle, kCrossed, MappingFrom(doorway.Link, DockSide::A));
    PlayFrame(content, handle, FrameAt(doorway.Along(DockSide::B, -0.5f),
                                       GravityFramePast(doorway.Link, DockSide::A, gravityFrame)),
              kCrossed, 0.1, Through(doorway.Link));
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedCrossings, 1u);
}

TEST(ParticleOwnGravity, TurnedOverWhereItIsAnEmitterTurnsTheFallOfWhatItHolds)
{
    ParticleTestContent content;
    const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
    const ParticleEffectHandle handle = content.Hold(drops, Vec3d::Zero());
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    PlayFrame(content, handle, FrameAt(Vec3d::Zero(), {}), 0, 0.1);
    const std::vector<Particle> before = Particles(content);
    PlayFrame(content, handle, FrameAt(Vec3d::Zero(), wall), 0, 0.1);
    const std::vector<Particle> after = Particles(content);
    ASSERT_GT(after.size(), before.size());
    for (std::size_t i = 0; i < before.size(); ++i)
        ExpectNear(after[i].Velocity, before[i].Velocity + DownOf(wall) * (kPull * 0.1f));
    EXPECT_TRUE(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).empty());
}

// Weightless on this wall, it was falling fast before its gravity turned: the opening ahead of it is still found.
TEST(ParticleOwnGravity, TurnedInTheAirItIsStillAsFastAsItWas)
{
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const Vec3d lift = UpOf(wall) * kPull;
    const Vec3d falls = lift - Vec3d::Up() * kPull;
    ParticleTestContent content;
    const DataAssetHandle drop = content.Add("asset://fx/drop.sdata", std::format(R"({{ "emitters": [ {{
        "bursts": [ {{ "count": 1 }} ], "lifetime": [30, 30], "speed": [0, 0], "gravity": 1,
        "acceleration": [{}, {}, {}] }} ] }})", lift.X, lift.Y, lift.Z));
    const Vec3d along = falls.Normalized();
    const Transform3f ahead{ along * (0.5f * falls.Magnitude() + 1.0f), ShortestTurnFromUp(along)
                                 * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f)), Vec3d::One() };
    const ResolvedLink door = MakeResolvedLink(kDoor, ahead, At(Vec3d(400.0f, 0.0f, 0.0f)));
    const ParticleEffectHandle handle = content.Hold(drop, Vec3d::Zero());
    for (int frame = 0; frame < 10; ++frame)
        PlayFrame(content, handle, FrameAt(Vec3d::Zero(), {}), 0, 0.1, Through(door));
    ASSERT_EQ(content.Runtime.LinkedStatesOf(*content.Runtime.Find(handle)).size(), 0u);
    std::uint32_t crossings = 0;
    for (int frame = 0; frame < 4; ++frame)
    {
        PlayFrame(content, handle, FrameAt(Vec3d::Zero(), wall), 0, 0.1, Through(door));
        crossings += content.Runtime.LastUpdate().Crossings;
    }
    EXPECT_EQ(crossings, 1u);
}

namespace
{
// Held up against the world's gravity by its own acceleration, it goes nowhere on the floor and flies off the ceiling.
constexpr std::string_view kWeightlessOnTheFloor = R"("lifetime": [2, 2], "speed": [2, 2], "shape": "cone", "angle": 0,
    "gravity": 1, "acceleration": [0, 9.81, 0], "size": [0.1, 0.1])";

ParticleViewer Watching(const Vec3d& at)
{
    const Vec3d eye = at + Vec3d(0.0f, 0.0f, 3.0f);
    return ParticleTestContent::ViewerOf(ParticleTestContent::CameraLooking(eye, at));
}
} // namespace

TEST(ParticleOwnGravity, WhetherAnEffectCouldComeIntoViewIsAskedOfItsOwnFall)
{
    const GravityFrame ceiling = GravityFrameTurnedBy(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    const ParticleViewer above = Watching(Vec3d(0.0f, 20.0f, 0.0f));
    const ParticleEnvironment environment{ .Viewers = std::span<const ParticleViewer>(&above, 1) };
    for (const auto& [gravityFrame, activity] : { std::pair{ GravityFrame{}, ParticleActivity::Paused },
                                             std::pair{ ceiling, ParticleActivity::Stepping } })
    {
        ParticleTestContent content;
        const DataAssetHandle vent = content.Add("asset://fx/vent.sdata",
            std::format(R"({{ "when_unseen": "pause", "emitters": [ {{ "rate": 20, {} }} ] }})", kWeightlessOnTheFloor));
        const ParticleEffectHandle handle = content.Hold(vent, Vec3d::Zero());
        PlayFrame(content, handle, FrameAt(Vec3d::Zero(), gravityFrame), 0, 0.1);
        PlayFrame(content, handle, FrameAt(Vec3d::Zero(), gravityFrame), 0, 0.1, environment);
        EXPECT_EQ(content.Runtime.Find(handle)->Activity, activity);
    }
}

TEST(ParticleOwnGravity, WhatWentThroughALinkIsWatchedForByTheFallItHasThere)
{
    const GravityFrame floor;
    for (const auto& [link, activity] : { std::pair{ LinkGravity::Preserved, ParticleActivity::Paused },
                                          std::pair{ LinkGravity::Carried, ParticleActivity::Stepping } })
    {
        const Doorway doorway(Quatf::Identity(), TurnedByDegrees(180.0f, 0.0f, 0.0f), link);
        ParticleTestContent content;
        const DataAssetHandle puff = content.Add("asset://fx/puff.sdata", std::format(
            R"({{ "when_unseen": "pause", "emitters": [ {{ "bursts": [ {{ "count": 1 }} ], {} }} ] }})", kWeightlessOnTheFloor));
        const Quatf aimed = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
        content.Runtime.Settings.MaxStepSeconds = 1.0f;
        ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = puff, .Seed = 1, .Kind = ParticleInstanceKind::Held,
                                              .Anchor = { .Entity = EntityId{ 1, 1 } } }));
        content.Runtime.Admit(content.Effects);
        const ParticleEffectHandle handle = content.Runtime.Started().front();
        const Vec3d at = doorway.Along(DockSide::A, -0.05f);
        content.Runtime.Place(handle, FrameAt(at, floor, aimed), 0);
        content.Runtime.Advance(content.Effects, 0.0, Through(doorway.Link));
        PlayFrame(content, handle, FrameAt(at, floor, aimed), 0, 0.05, Through(doorway.Link));
        ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 1u);

        const ParticleViewer above = Watching(doorway.HallDoor.Position + Vec3d(0.0f, 20.0f, 0.0f));
        ParticleEnvironment environment = Through(doorway.Link);
        environment.Viewers = std::span<const ParticleViewer>(&above, 1);
        PlayFrame(content, handle, FrameAt(at, floor, aimed), 0, 0.05, environment);
        EXPECT_EQ(content.Runtime.Find(handle)->Activity, activity);
    }
}

// Weightless in the World's gravity, off the ceiling it falls up into an opening above.
TEST(ParticleOwnGravity, AnOpeningIsLookedForAsFarAsItsOwnFallTakesIt)
{
    ParticleTestContent content;
    (void)Emit(content, std::format(R"({{ "bursts": [ {{ "count": 1 }} ], {} }})",
                                    R"("lifetime": [30, 30], "speed": [0, 0], "gravity": 1, "acceleration": [0, 9.81, 0])"),
               Vec3d::Zero(), Vec3d::Up(), GravityFrameTurnedBy(TurnedByDegrees(180.0f, 0.0f, 0.0f)));
    const Transform3f above{ Vec3d(0.0f, 4.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f)), Vec3d::One() };
    const ResolvedLink door = MakeResolvedLink(kDoor, above, At(Vec3d(400.0f, 0.0f, 0.0f)));
    std::uint32_t crossings = 0;
    for (int step = 0; step < 8; ++step)
    {
        content.Runtime.Update(content.Effects, 0.1, Through(door));
        crossings += content.Runtime.LastUpdate().Crossings;
    }
    EXPECT_EQ(crossings, 1u);
}

// The same past a link that carries gravity: a second opening is above where it comes out onto the ceiling.
TEST(ParticleOwnGravity, PastALinkAnOpeningIsLookedForAsFarAsItsFallThereTakesIt)
{
    const Doorway doorway(Quatf::Identity(), TurnedByDegrees(180.0f, 0.0f, 0.0f), LinkGravity::Carried);
    const Transform3f above{ doorway.HallDoor.Position + Vec3d(0.0f, 4.0f, 0.0f),
                             Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f)), Vec3d::One() };
    const ResolvedLink links[] = { doorway.Link,
                                   MakeResolvedLink(LinkId{ 0xd2 }, above, At(Vec3d(400.0f, 0.0f, 0.0f)), Vec2d{ 9.0f, 9.0f }) };
    ParticleTestContent content;
    (void)Emit(content, std::format(R"({{ "bursts": [ {{ "count": 1 }} ], {} }})",
                                    R"("lifetime": [30, 30], "shape": "cone", "angle": 0, "speed": [0.5, 0.5],
                                       "gravity": 1, "acceleration": [0, 9.81, 0])"),
               doorway.Along(DockSide::A, -0.02f), doorway.Into(DockSide::A), {});
    std::uint32_t crossings = 0;
    for (int step = 0; step < 12; ++step)
    {
        content.Runtime.Update(content.Effects, 0.1, { .Links = links });
        crossings += content.Runtime.LastUpdate().Crossings;
    }
    EXPECT_EQ(crossings, 2u);
}

// Drawn where it fell to, not below where it was given off.
TEST(ParticleOwnGravity, ItIsCulledByWhereItsOwnFallTookIt)
{
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    ParticleTestContent content;
    content.Runtime.Settings.MaxStepSeconds = 2.0f;
    (void)Emit(content, kDrops, Vec3d::Zero(), Vec3d::Up(), wall);
    content.Runtime.Update(content.Effects, 2.0);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const auto visibleAt = [&](const Vec3d& at) {
        const Vec3d eye = at + Vec3d(0.0f, 0.0f, 3.0f);
        extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(eye, at), nullptr,
                          std::numeric_limits<std::uint32_t>::max(), frame);
        return frame.EmittersVisible;
    };
    EXPECT_EQ(visibleAt(DownOf(wall) * 15.0f), 1u);
    EXPECT_EQ(visibleAt(Vec3d(0.0f, -15.0f, 0.0f)), 0u);
}

namespace
{
Vec3d AxisOf(const ParticleRenderInstance& instance) { return UnpackOctahedral(instance.AxisSoft); }
} // namespace

// On the side it was given off and on the far one, an upright quad stands along the way up there and a flat one
// lies across it.
TEST(ParticleOwnGravity, UprightAndFlatQuadsStandAndLieByTheWayUpOfWhereTheyAre)
{
    constexpr std::string_view quads = R"({ "bursts": [ { "count": 1 } ], "lifetime": [30, 30], "shape": "cone",
        "angle": 0, "speed": [4, 4], "size": [0.2, 0.2], "facing": "upright" },
      { "bursts": [ { "count": 1 } ], "lifetime": [30, 30], "shape": "cone", "angle": 0, "speed": [4, 4],
        "size": [0.6, 0.6], "facing": "flat" })";
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        const Doorway doorway(passing.Room, passing.Hall, passing.Gravity);
        const GravityFrame before = GroundAt(passing, passing.Entered);
        ParticleTestContent content;
        (void)Emit(content, quads, doorway.Along(passing.Entered, -1.0f), doorway.Into(passing.Entered), before);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        const auto drawn = [&](const GravityFrame& gravityFrame) {
            extractor.Extract(content.Runtime,
                              ParticleTestContent::CameraLooking(Vec3d(20.0f, 1.0f, 100.0f), Vec3d(20.0f, 1.0f, 0.0f)),
                              nullptr, std::numeric_limits<std::uint32_t>::max(), frame);
            ASSERT_EQ(frame.Instances.size(), 2u);
            for (const ParticleRenderInstance& instance : frame.Instances)
                // The record holds an axis to some hundredths of a degree.
                EXPECT_GT(AxisOf(instance).Dot(UpOf(gravityFrame)), 0.99999f);
        };
        drawn(before);
        content.Runtime.Update(content.Effects, 0.5, Through(doorway.Link));
        ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 2u);
        drawn(GravityFramePast(doorway.Link, passing.Entered, before));
    }
}

// Gravity that is not carried leaves the way up alone, and the way the effect faces turns with the link all the same.
TEST(ParticleOwnGravity, QuadsOnTheNormalTurnWithTheLinkTheyPass)
{
    constexpr std::string_view quads = R"({ "bursts": [ { "count": 1 } ], "lifetime": [30, 30], "shape": "cone",
        "angle": 0, "speed": [4, 4], "size": [0.2, 0.2], "facing": "upright", "facing_axis": "normal" })";
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        const Doorway doorway(passing.Room, passing.Hall, passing.Gravity);
        const Vec3d into = doorway.Into(passing.Entered);
        ParticleTestContent content;
        (void)Emit(content, quads, doorway.Along(passing.Entered, -1.0f), into, GroundAt(passing, passing.Entered));
        content.Runtime.Update(content.Effects, 0.5, Through(doorway.Link));
        ASSERT_EQ(content.Runtime.LastUpdate().Crossings, 1u);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        extractor.Extract(content.Runtime,
                          ParticleTestContent::CameraLooking(Vec3d(20.0f, 1.0f, 100.0f), Vec3d(20.0f, 1.0f, 0.0f)),
                          nullptr, std::numeric_limits<std::uint32_t>::max(), frame);
        ASSERT_EQ(frame.Instances.size(), 1u);
        EXPECT_GT(AxisOf(frame.Instances[0]).Dot(MappingFrom(doorway.Link, passing.Entered).Rotation.RotateVector(into)),
                  0.99999f);
    }
}

// What a particle's contact plays falls the way the particle did where it struck, past a link too.
TEST(ParticleOwnGravity, AContactEffectFallsTheWayTheParticleThatStruckDid)
{
    const Quatf wall = TurnedByDegrees(0.0f, 0.0f, 90.0f);
    for (const LinkGravity link : { LinkGravity::Preserved, LinkGravity::Carried })
    {
        const Doorway doorway(Quatf::Identity(), wall, link);
        PhysicsWorld physics;
        const PhysicsQueries queries(physics);
        BodyDesc block;
        block.Shape = CollisionShape::MakeBox(Vec3d(3.0f, 3.0f, 0.25f));
        block.Position = doorway.Along(DockSide::B, -1.0f);
        block.Rotation = doorway.HallDoor.Rotation;
        block.Motion = BodyMotion::Static;
        block.Layer = CollisionLayer::Static;
        (void)physics.AddBody(block);
        for (const float speed : { 4.0f, 40.0f })
        {
            ParticleTestContent content;
            (void)content.Add("asset://fx/splash.sdata", std::format(R"({{ "emitters": [ {} ] }})", kPellet));
            const std::string spark = std::format(R"({{ "bursts": [ {{ "count": 1 }} ], "lifetime": [30, 30],
                "shape": "cone", "angle": 0, "speed": [{0}, {0}], "collides": true, "on_contact": "destroy",
                "contact_effect": "asset://fx/splash.sdata" }})", speed);
            (void)Emit(content, spark, doorway.Along(DockSide::A, -0.5f), doorway.Into(DockSide::A), {});
            ParticleEnvironment environment = Through(doorway.Link);
            environment.Collision = &queries;
            std::uint32_t struck = 0;
            for (int step = 0; step < 10 && struck == 0; ++step)
            {
                content.Runtime.Update(content.Effects, 0.1, environment);
                struck = content.Runtime.LastUpdate().ContactEffects;
            }
            ASSERT_EQ(struck, 1u) << speed;
            content.Runtime.Update(content.Effects, 0.0, environment);
            ASSERT_EQ(content.Runtime.Started().size(), 1u);
            EXPECT_TRUE(SameFrameBytes(content.Runtime.Find(content.Runtime.Started().front())->Frame.GravityFrame,
                                       GravityFramePast(doorway.Link, DockSide::A, {})))
                << speed << " m/s";
        }
    }
}

namespace
{
// Wandering smoke given off on the floor, a wall, the ceiling and a slope, a spray through a door that carries gravity,
// and an emitter carried through it. In the end the link goes, and no particle is near an opening: workers move all.
ParticleStateBytes PlayedOnEveryGround(JobSystem* jobs, std::uint32_t& crossings)
{
    const Doorway doorway(Quatf::Identity(), TurnedByDegrees(0.0f, 0.0f, 90.0f), LinkGravity::Carried);
    ParticleTestContent content({ .Particles = 131072, .BlockSize = 32, .Effects = 16, .SpawnRequests = 16 });
    const std::string wander = R"("max_particles": 9000, "rate": 4000, "duration": 1000, "lifetime": [1.5, 2.5],
        "shape": "cone", "angle": 40, "speed": [1, 4], "drag": 0.4, "gravity": 0.3, "wind": 1,
        "turbulence": 0.5, "turbulence_frequency": 2)";
    const DataAssetHandle smoke = content.Add("asset://fx/smoke.sdata", std::format(R"({{ "emitters": [
        {{ {} }}, {{ {}, "render": "ribbon" }} ] }})", wander, wander));
    for (const TurnedUp& ground : TurnsOntoAnything())
    {
        const GravityFrame gravityFrame = GravityFrameTurnedBy(ground.Rotation);
        EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = smoke,
                                              .Point = Vec3d(0.0f, 0.0f, -60.0f),
                                              .Normal = Vec3d::Zero(),
                                              .Seed = 11,
                                              .GravityFrame = gravityFrame }));
    }
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = smoke,
                                          .Point = doorway.Along(DockSide::A, -1.5f),
                                          .Normal = doorway.Into(DockSide::A),
                                          .Seed = 14 }));
    const ParticleEffectHandle carried = content.Hold(smoke, doorway.Along(DockSide::A, -2.0f), 16);
    const GravityFrame past = GravityFramePast(doorway.Link, DockSide::A, {});
    bool isPast = false;
    for (int frame = 0; frame < 90; ++frame)
    {
        const float along = -2.0f + 0.05f * static_cast<float>(frame);
        if (along >= 0.0f && !std::exchange(isPast, true))
            content.Runtime.NoteRelocation(carried, 1, doorway.Link.AToB);
        const ParticleEmitterFrame at = isPast
            ? FrameAt(doorway.Link.AToB.TransformPoint(doorway.Along(DockSide::A, along)), past)
            : FrameAt(doorway.Along(DockSide::A, along), {});
        ParticleEnvironment environment = frame < 60 ? Through(doorway.Link) : ParticleEnvironment{};
        environment.Wind = Vec3d(0.5f, 0.0f, 0.2f);
        environment.Jobs = jobs;
        PlayFrame(content, carried, at, isPast ? 1 : 0, 1.0 / 60.0 + 0.0013 * (frame % 3), environment);
        crossings += content.Runtime.LastUpdate().Crossings;
    }
    EXPECT_FALSE(content.Runtime.LinkedStatesOf(*content.Runtime.Find(carried)).empty());
    return content.StateBytes();
}
} // namespace

TEST(ParticleOwnGravity, AnyNumberOfWorkersMovesThemAlikeOnEveryGround)
{
    std::uint32_t crossings = 0;
    const ParticleStateBytes serial = PlayedOnEveryGround(nullptr, crossings);
    ASSERT_GT(crossings, 1000u);
    ASSERT_GE(serial.Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to move across workers";
    for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
    {
        JobSystem jobs(workers);
        EXPECT_TRUE(PlayedOnEveryGround(&jobs, crossings).BitwiseEqual(serial)) << workers << " workers";
    }
}

namespace
{
enum class HandPose : std::uint8_t
{
    FromTheBody,
    // The hand has a WorldTransformHistory, which then decides what is drawn of it.
    ItsOwn,
};

// A body in front of an opening, another hanging from it, and an effect on that one.
struct HangingEmitter
{
    HangingEmitter(const Doorway& doorway, const GravityFrame& gravityFrame, HandPose handPose = HandPose::FromTheBody)
        : Opening(doorway)
        , Drops(Content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops)))
    {
        const StoragePartitionId partition = PersistentStoragePartition;
        Body = Spawn(partition, { doorway.Along(DockSide::A, -0.5f), Quatf::Identity(), Vec3d::One() });
        Hand = Spawn(partition, { Vec3d(0.0f, 0.0f, 0.1f), Quatf::Identity(), Vec3d::One() });
        Entities().AddComponent(Hand, Parent{ Body });
        Entities().AddComponent(Body, WorldTransformHistory{});
        if (handPose == HandPose::ItsOwn)
            Entities().AddComponent(Hand, WorldTransformHistory{});
        if (!FallsAsTheWorldDoes(gravityFrame))
            Entities().AddComponent<GravityFrame>(Body, gravityFrame);
        Partitions.Add(partition);
        for (int tick = 0; tick < 2; ++tick)
            Capture();
    }

    World& Entities() { return Zones.Entities(); }

    EntityId Spawn(StoragePartitionId partition, const Transform3f& at)
    {
        const EntityId entity = Entities().CreateEntity(partition);
        Entities().AddComponent(entity, LocalTransform{ at });
        if (!Entities().HasComponent<WorldTransform>(entity))
            Entities().AddComponent(entity, WorldTransform{ at });
        return entity;
    }

    void Capture() { CaptureWorldTransformHistory(Entities(), Partitions, false); }

    // The tick in which the body goes through, half way along it.
    void Cross()
    {
        GoThrough(Opening, 0.5f);
        Capture();
    }

    void GoThrough(const Doorway& doorway, float tickFraction)
    {
        PutBodyAt(doorway.Along(DockSide::A, 0.0f));
        RigidRelocation relocation = RelocationThrough(Entities(), doorway.Link, DockSide::A);
        relocation.TickFraction = tickFraction;
        ASSERT_EQ(RelocateEntity(Entities(), Body, relocation).Outcome, RelocationOutcome::Relocated);
        PutBodyAt(doorway.Along(DockSide::B, -0.5f));
    }

    void PutBodyAt(const Vec3d& position)
    {
        Entities().TryGet<LocalTransform>(Body)->Value.Position = position;
        Entities().TryGet<WorldTransform>(Body)->Value.Position = position;
    }

    void Hold(std::uint64_t key)
    {
        EXPECT_TRUE(Content.Runtime.Enqueue({ .Effect = Drops, .Seed = key, .Kind = ParticleInstanceKind::Held,
                                              .Holder = { .Entity = Body, .Key = key }, .Anchor = { .Entity = Hand } }));
    }

    // Every effect, however long it has been there.
    void ExpectAllFallBy(const GravityFrame& gravityFrame, std::size_t effects)
    {
        const std::vector<GravityFrame> given = Given();
        EXPECT_EQ(given.size(), effects);
        for (const GravityFrame& each : given)
            ExpectNear(UpOf(each), UpOf(gravityFrame));
    }

    void Draw(double alpha, double seconds = 1.0 / 60.0)
    {
        Content.Runtime.Admit(Content.Effects);
        Anchoring.Place(Entities(), Partitions, alpha, Content.Runtime, Content.Effects);
        Content.Runtime.Advance(Content.Effects, seconds, Through(Opening.Link));
    }

    std::vector<GravityFrame> Given()
    {
        std::vector<GravityFrame> out;
        Content.Runtime.ForEachAnchored([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
            out.push_back(instance.Frame.GravityFrame);
        });
        return out;
    }

    const Doorway& Opening;
    LinkedZones Zones;
    ParticleTestContent Content;
    ParticleAnchoring Anchoring;
    StoragePartitionSet Partitions;
    DataAssetHandle Drops;
    EntityId Body;
    EntityId Hand;
};

std::vector<TurnedUp> FloorWallAndSlope()
{
    return { { "on the floor", Quatf::Identity() }, TurnsOntoWallsAndCeiling()[2],
             { "on no axis at all", TurnedByDegrees(37.0f, 71.0f, -112.0f) } };
}

struct EntityCrossing
{
    std::string Name;
    Quatf Room;
    Quatf Hall;
    LinkGravity Gravity;
};

std::vector<EntityCrossing> EveryEntityCrossing()
{
    const std::vector<TurnedUp> grounds = FloorWallAndSlope();
    std::vector<EntityCrossing> crossings;
    for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
        for (const TurnedUp& room : grounds)
            for (const TurnedUp& hall : grounds)
                crossings.push_back({ room.Name + ", " + hall.Name + (gravity == LinkGravity::Carried ? ", carried" : ", preserved"),
                                      room.Rotation, hall.Rotation, gravity });
    return crossings;
}
} // namespace

// Only a root carries a gravity frame, and it is the far side's from the tick the root crosses in, though frames of
// that tick are drawn from before the opening.
TEST(ParticleOwnGravity, AnEffectOnAChildFallsAsItsRootDoesOnTheSideItIsDrawn)
{
    for (const EntityCrossing& crossing : EveryEntityCrossing())
        for (const HandPose handPose : { HandPose::FromTheBody, HandPose::ItsOwn })
        {
            SCOPED_TRACE(crossing.Name + (handPose == HandPose::ItsOwn ? ", a hand with a history" : ""));
            const Doorway doorway(crossing.Room, crossing.Hall, crossing.Gravity);
            const GravityFrame before = GravityFrameTurnedBy(crossing.Room);
            HangingEmitter fixture(doorway, before, handPose);
            fixture.Hold(1);
            fixture.Draw(1.0);
            fixture.ExpectAllFallBy(before, 1);

            fixture.Cross();
            fixture.Hold(2);
            fixture.Draw(0.2);
            fixture.ExpectAllFallBy(before, 2);
            // The next frame runs no tick, so it has no relocation of its own to ask.
            ClearFrameRelocations(fixture.Entities());
            fixture.Draw(0.4);
            fixture.ExpectAllFallBy(before, 2);

            fixture.Draw(0.8);
            fixture.ExpectAllFallBy(GravityFrameOf(fixture.Entities(), fixture.Body), 2);
            fixture.ExpectAllFallBy(GravityFramePast(doorway.Link, DockSide::A, before), 2);
        }
}

// Frames that run no tick still draw the body from before the opening, and the frame's record of its crossing is gone.
TEST(ParticleOwnGravity, FirstPlacedInAFrameWithoutATickItFallsAsItsAnchorIsDrawnFalling)
{
    for (const EntityCrossing& crossing : EveryEntityCrossing())
        for (const HandPose handPose : { HandPose::FromTheBody, HandPose::ItsOwn })
        {
            SCOPED_TRACE(crossing.Name + (handPose == HandPose::ItsOwn ? ", a hand with a history" : ""));
            const Doorway doorway(crossing.Room, crossing.Hall, crossing.Gravity);
            const GravityFrame before = GravityFrameTurnedBy(crossing.Room);
            HangingEmitter fixture(doorway, before, handPose);
            fixture.Cross();
            ClearFrameRelocations(fixture.Entities());
            fixture.Hold(1);
            fixture.Draw(0.4);
            fixture.ExpectAllFallBy(before, 1);
            fixture.Draw(0.8);
            fixture.ExpectAllFallBy(GravityFramePast(doorway.Link, DockSide::A, before), 1);
        }
}

// Through a second doorway later in the same tick. It is drawn before the first until it is past both.
TEST(ParticleOwnGravity, ThroughTwoOpeningsInOneTickItFallsAsBeforeTheFirstUntilItIsDrawnPastBoth)
{
    const Doorway second(TurnedByDegrees(0.0f, 0.0f, 90.0f), TurnedByDegrees(180.0f, 0.0f, 0.0f), LinkGravity::Carried);
    for (const EntityCrossing& crossing : EveryEntityCrossing())
    {
        SCOPED_TRACE(crossing.Name);
        const Doorway first(crossing.Room, crossing.Hall, crossing.Gravity);
        const GravityFrame before = GravityFrameTurnedBy(crossing.Room);
        HangingEmitter fixture(first, before);
        fixture.Hold(1);
        fixture.Draw(1.0);

        fixture.GoThrough(first, 0.25f);
        fixture.GoThrough(second, 0.75f);
        fixture.Capture();
        fixture.Hold(2);
        for (const double alpha : { 0.1, 0.5, 0.7 })
        {
            fixture.Draw(alpha);
            fixture.ExpectAllFallBy(before, 2);
        }
        fixture.Draw(0.9);
        const GravityFrame between = GravityFramePast(first.Link, DockSide::A, before);
        fixture.ExpectAllFallBy(GravityFramePast(second.Link, DockSide::A, between), 2);
    }
}

// As a machine that mirrors it moves it: at once and with no path. A snap keeps no up from before it, so an effect
// first placed before the capture that closes it falls by the frame the body has by then.
TEST(ParticleOwnGravity, AnEffectPlacedBeforeAMirroredSnapFallsAsItDidAndOnePlacedAfterItFallsTheNewWay)
{
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const GravityFrame ceiling = GravityFrameTurnedBy(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    const Doorway doorway(Quatf::Identity(), Quatf::Identity(), LinkGravity::Preserved);
    HangingEmitter fixture(doorway, wall);
    World& world = fixture.Entities();
    fixture.Hold(1);
    fixture.Draw(1.0);

    fixture.PutBodyAt(doorway.Along(DockSide::B, -0.5f));
    RequestTransformHistorySnapForSerial(world, fixture.Body);
    ++world.TryGet<RelocationSerial>(fixture.Body)->Value;
    ASSERT_TRUE(SetGravityFrame(world, fixture.Body, ceiling.Rotation, { "test" }));
    fixture.Hold(2);
    fixture.Draw(0.5);
    const std::vector<GravityFrame> given = fixture.Given();
    ASSERT_EQ(given.size(), 2u);
    ExpectNear(UpOf(given[0]), UpOf(wall));
    ExpectNear(UpOf(given[1]), UpOf(ceiling));

    fixture.Capture();
    fixture.Draw(0.5);
    fixture.ExpectAllFallBy(ceiling, 2);
}

namespace
{
// A shot with drops held on it, fired by somebody on `ground` at a doorway 2.5 m in front of them.
struct ShotWithATrail : bolt_through_link::BoltThroughLink
{
    ShotWithATrail(const Doorway& doorway, const GravityFrame& ground, DockSide entered)
        : BoltThroughLink(doorway.RoomDoor, doorway.HallDoor, bolt_through_link::DoorCollision::Ignored,
                          bolt_through_link::kDt, doorway.Link.Gravity)
        , Opening(Zones.Links().Active().front())
    {
        // An anchor's path is found through a link that lets no particle in, so none falls back through it.
        Opening.Directions = 0;
        if (!FallsAsTheWorldDoes(ground))
            Entities().AddComponent<GravityFrame>(Shooter, ground);
        Bolt([](Projectile& projectile) {
            projectile.GravityScale = 1.0f;
            projectile.Lifetime = 30.0f;
        });
        Shot = Launch(doorway.Door(entered).TransformPoint(Vec3d(0.0f, 0.8f, -2.5f)), Shooter, doorway.Into(entered));
        const DataAssetHandle drops =
            Content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
        EXPECT_TRUE(Content.Runtime.Enqueue({ .Effect = drops, .Seed = 1, .Kind = ParticleInstanceKind::Held,
                                              .Holder = { .Entity = Shot, .Key = 1 }, .Anchor = { .Entity = Shot } }));
    }

    void Fly()
    {
        Tick();
        Entities().TryGet<WorldTransform>(Shot)->Value = Entities().TryGet<LocalTransform>(Shot)->Value;
        CaptureWorldTransformHistory(Entities(), Logic, false);
    }

    void Draw(double alpha, double seconds)
    {
        Content.Runtime.Admit(Content.Effects);
        Anchoring.Place(Entities(), Logic, alpha, Content.Runtime, Content.Effects);
        Content.Runtime.Advance(Content.Effects, seconds, Through(Opening));
        ClearFrameRelocations(Entities());
    }

    GravityFrame Trail()
    {
        GravityFrame gravityFrame;
        Content.Runtime.ForEachAnchored([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
            gravityFrame = instance.Frame.GravityFrame;
        });
        return gravityFrame;
    }

    ResolvedLink Opening;
    ParticleTestContent Content;
    ParticleAnchoring Anchoring;
    EntityId Shot;
};
} // namespace

// Fired from the floor, a wall, the ceiling and a slope. Its drops fall by the shot's own frame, which it was given as
// it was fired, and past a link by what the link left of that, from the frame that first draws the shot past it.
TEST(ParticleOwnGravity, AShotsTrailFallsAsTheShotDoesBeforeALinkAndPastIt)
{
    constexpr int kTicks = 8;
    for (const Passing& passing : EveryPassing())
    {
        SCOPED_TRACE(passing.Name);
        const Doorway doorway(passing.Room, passing.Hall, passing.Gravity);
        const GravityFrame before = GroundAt(passing, passing.Entered);
        const GravityFrame past = GravityFramePast(doorway.Link, passing.Entered, before);
        ShotWithATrail shot(doorway, before, passing.Entered);
        std::size_t leftBehind = 0;
        std::size_t givenPast = 0;
        for (int tick = 0; tick < kTicks; ++tick)
        {
            const bool wasPast = RelocationSerialOf(shot.Entities(), shot.Shot) > 0;
            shot.Fly();
            const bool crossesNow = !wasPast && RelocationSerialOf(shot.Entities(), shot.Shot) > 0;
            // Two and a half metres at a metre a tick: it crosses half way along the third.
            ASSERT_EQ(crossesNow, tick == 2);
            for (const double alpha : { 0.25, 0.4, 1.0 })
            {
                shot.Draw(alpha, bolt_through_link::kDt / 3.0);
                const bool drawnPast = wasPast || (crossesNow && alpha > 0.5);
                ExpectNear(UpOf(shot.Trail()), UpOf(drawnPast ? past : before));
                EXPECT_EQ(shot.Content.Runtime.LastUpdate().RefusedCrossings, 0u);
                leftBehind = givenPast = 0;
                for (const Particle& particle : Particles(shot.Content))
                {
                    ExpectOnlyFallen(particle);
                    const bool besideTheEntry =
                        (particle.Position - doorway.Along(passing.Entered, 0.0f)).Magnitude() < 20.0f;
                    ExpectNear(UpOf(particle.GravityFrame), UpOf(besideTheEntry ? before : past));
                    ++(besideTheEntry ? leftBehind : givenPast);
                }
            }
        }
        EXPECT_GT(leftBehind, 15u);
        EXPECT_GT(givenPast, 40u);
    }
}

TEST(ParticleOwnGravity, AnEffectOnASocketFallsAsTheBodyDoes)
{
    attach_test::AttachFixture fixture;
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const EntityId body = fixture.MakeBody(attach_test::kElsewhere);
    fixture.Entities.AddComponent<GravityFrame>(body, wall);
    (void)fixture.Bound(fixture.RigHandle);
    ParticleTestContent content;
    const DataAssetHandle drops = content.Add("asset://fx/drops.sdata", std::format(R"({{ "emitters": [ {} ] }})", kDrops));
    ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = drops, .Seed = 1, .Kind = ParticleInstanceKind::Held,
                                          .Holder = { .Entity = body, .Key = 1 },
                                          .Anchor = { .Entity = body, .Socket = "hand_r" } }));
    StoragePartitionSet partitions;
    partitions.Add(attach_test::kElsewhere);
    ParticleAnchoring anchoring;
    content.Runtime.Admit(content.Effects);
    const ParticleEffectHandle handle = content.Runtime.Started().front();
    anchoring.Place(fixture.Entities, partitions, 1.0, content.Runtime, content.Effects);
    const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
    EXPECT_GT(instance.Frame.Origin.Magnitude(), 0.5f) << "at the hand";
    EXPECT_TRUE(SameFrameBytes(instance.Frame.GravityFrame, wall));
}
