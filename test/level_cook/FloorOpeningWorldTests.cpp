// The floor opening world (templates/fps/assets/floor_opening.sworld) as authored:
// its links validate, and each opening in it does what docs/zone/links.md,
// "Openings in a floor", says it does.

#include "AuthoredLinkWorld.h"

#include <movement/components/CharacterFacts.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

using namespace AuthoredLinkWorldTest;

namespace
{
    struct FloorOpeningWorld : LinkCrossingTest::LinkCrossingHost
    {
        FloorOpeningWorld()
        {
            AuthoredLinkWorld("floor_opening").StandUpIn(*this);
            Movers.RecordSweeps(true);
        }

        // Walks under gravity, keeping the speed the last tick fell at.
        void Walk(EntityId character, const Vec3d& across, int ticks)
        {
            for (int tick = 0; tick < ticks; ++tick)
            {
                const World& world = Runtime.Entities();
                const KinematicState* motion = world.TryGet<KinematicState>(character);
                const float falling =
                    motion == nullptr || Stands(character) ? 0.0f : std::min(motion->Velocity.Y, 0.0f);
                const float down = std::max(falling - 9.81f * LinkCrossingTest::kDt, -50.0f);
                Tick(character, Vec3d(across.X, down, across.Z));
            }
        }

        [[nodiscard]] bool Stands(EntityId character) const
        {
            return Runtime.Entities().TryGet<SupportState>(character)->Kind == SupportKind::Stable;
        }

        std::uint64_t Crossings(EntityId character)
        {
            return RelocationSerialOf(Runtime.Entities(), character);
        }

        EntityId Standing(float x, float z) { return Character(Vec3d{ x, 0.92f, z }, PersistentStoragePartition); }
    };
}

TEST(FloorOpeningWorld, ItsLinksValidate)
{
    const AuthoredLinkWorld world("floor_opening");
    ASSERT_EQ(world.Links.size(), 4u);
    ASSERT_EQ(world.Apertures.size(), 8u);
    world.ExpectLinksValidate();
}

TEST(FloorOpeningWorld, TheDropLandsInTheHallAndTheDoorwayLeadsBackUp)
{
    FloorOpeningWorld fx;
    const EntityId walker = fx.Standing(0.0f, -1.0f);
    fx.Walk(walker, Vec3d(0.0f, 0.0f, -3.0f), 40);
    fx.Walk(walker, Vec3d::Zero(), 120);
    ASSERT_EQ(fx.Crossings(walker), 1u);
    EXPECT_TRUE(fx.Stands(walker));
    EXPECT_NEAR(fx.Centre(walker).X, 200.0f, 1.0f);
    EXPECT_NEAR(fx.Centre(walker).Y, 0.92f, 0.03f);

    // Round the endless drop in the hall's floor, then out of its east wall.
    fx.Walk(walker, Vec3d(0.0f, 0.0f, 3.0f), 55);
    fx.Walk(walker, Vec3d(5.0f, 0.0f, 0.0f), 115);
    fx.Walk(walker, Vec3d(0.0f, 0.0f, -(fx.Centre(walker).Z)), 60);
    for (int tick = 0; tick < 120 && fx.Crossings(walker) == 1u; ++tick)
        fx.Walk(walker, Vec3d(3.0f, 0.0f, 0.0f), 1);
    EXPECT_EQ(fx.Crossings(walker), 2u) << "stopped at (" << fx.Centre(walker).X << ", " << fx.Centre(walker).Y << ", "
                                        << fx.Centre(walker).Z << ")";
    EXPECT_LT(fx.Centre(walker).X, 8.0f) << "in the upper room again";
}

// Its ceiling stands over its floor: a fall through it goes round, faster each
// time, until the limit on speed holds it. Every pass finds the opening.
TEST(FloorOpeningWorld, TheEndlessDropIsFallenThroughAtTheSpeedLimit)
{
    FloorOpeningWorld fx;
    const EntityId faller = fx.Standing(206.0f, 0.0f);
    fx.Walk(faller, Vec3d::Zero(), 600);
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 0u);
    EXPECT_GT(fx.Crossings(faller), 40u);
    EXPECT_NEAR(fx.Centre(faller).X, 206.0f, 0.1f);
    EXPECT_NEAR(std::as_const(fx.Runtime).Entities().TryGet<KinematicState>(faller)->Velocity.Y,
                -50.0f, 0.5f);
}

TEST(FloorOpeningWorld, TheOneWayOpeningIsFloor)
{
    FloorOpeningWorld fx;
    const EntityId walker = fx.Standing(-4.0f, 5.5f);
    for (int tick = 0; tick < 120; ++tick)
    {
        fx.Walk(walker, Vec3d(0.0f, 0.0f, -2.5f), 1);
        ASSERT_NEAR(fx.Centre(walker).Y, 0.92f, 0.03f) << "tick " << tick;
    }
    EXPECT_EQ(fx.Crossings(walker), 0u);
    EXPECT_LT(fx.Centre(walker).Z, 1.0f) << "walked all the way over";
}

// Skipped unless SENCHA_FLOOR_OPENING_BENCH_OUT names the JSON to write
// (docs/physics/local-collision.md, "Cost").
TEST(FloorOpeningWorldBench, Generate)
{
    const char* out = std::getenv("SENCHA_FLOOR_OPENING_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_FLOOR_OPENING_BENCH_OUT to record the floor opening world's local collision build bench";
    RecordLocalCollisionBuilds("floor_opening", out, Bench::RepsFromEnvironment("SENCHA_FLOOR_OPENING_BENCH_REPS", 12));
}
