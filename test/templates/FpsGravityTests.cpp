#include "FpsApproachWalk.h"

#include "../support/AngleBetween.h"

#include <camera/PresentedFrame.h>
#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <core/console/ConsoleService.h>
#include <movement/MovementIntent.h>
#include <participant/ParticipantLifecycle.h>
#include <participant_spawn/ParticipantBodySpawns.h>
#include <pawn/PawnKit.h>
#include <pawn/PlayerStart.h>
#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// The fps pawn turned onto a wall from the console, walked and jumped there by its own keys, and set back.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsGravity, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    // A pawn is handed over some ticks into its fall, sooner or later as the level loads, so ticks are counted
    // from when it has stood this many.
    constexpr int kTicksStoodFirst = 30;
    constexpr int kTurnedAtTick = 60;
    constexpr int kWalksFromTick = 180;
    constexpr int kJumpsAtTick = 220;
    constexpr int kStopsAtTick = 300;
    constexpr int kSetBackAtTick = 360;
    constexpr int kEndsAtTick = 480;

    struct Moment
    {
        Vec3d Position;
        Vec3d Velocity;
        Vec3d Up;
        SupportKind Support = SupportKind::None;
        AimAngles Look;
        Vec3d Aimed;
        Vec3d Wish;
        Quatf Body;
    };

    std::uint64_t HashOf(const Moment& moment)
    {
        std::uint64_t hash = 14695981039346656037ull;
        const Vec3d body(moment.Body.X, moment.Body.Y, moment.Body.Z);
        for (const Vec3d& value : { moment.Position, moment.Velocity, moment.Up, moment.Aimed, moment.Wish, body })
            for (const float component : { value.X, value.Y, value.Z })
                hash = (hash ^ std::bit_cast<std::uint32_t>(component)) * 1099511628211ull;
        return (hash ^ static_cast<std::uint64_t>(moment.Support)) * 1099511628211ull;
    }

    struct GravityProbe
    {
        Engine* Host = nullptr;
        std::vector<Moment> Moments;
        // Whether the console turns it onto the wall, and whether the right stick turns its look as it walks.
        bool TurnsOntoTheWall = true;
        bool LooksAbout = false;
        // Of the views drawn while it stands, how far the worst is off the aim, in radians.
        float ViewOffAim = 0.0f;
        int ViewsDrawn = 0;
        int Stood = 0;
        int Frames = 0;

        void Say(std::string_view line)
        {
            const ConsoleResult said = Host->Console().ExecuteLine(line);
            EXPECT_TRUE(said.Succeeded()) << line << (said.Output.empty() ? "" : ": " + said.Output.front().Text);
        }

        void PostFixed(PostFixedContext& ctx)
        {
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn) || world.TryGet<KinematicState>(pawn) == nullptr)
                return;
            if (Stood < kTicksStoodFirst)
            {
                Stood += world.TryGet<SupportState>(pawn)->Kind == SupportKind::Stable ? 1 : 0;
                return;
            }
            Moments.push_back({ .Position = world.TryGet<LocalTransform>(pawn)->Value.Position,
                                .Velocity = world.TryGet<KinematicState>(pawn)->Velocity,
                                .Up = GravityOf(world, pawn).Up,
                                .Support = world.TryGet<SupportState>(pawn)->Kind,
                                .Look = { world.TryGet<LookOrientation>(pawn)->Yaw, world.TryGet<LookOrientation>(pawn)->Pitch },
                                .Aimed = AimOf(world, pawn).Direction,
                                .Wish = world.TryGet<MovementIntent>(pawn)->WishDir,
                                .Body = world.TryGet<LocalTransform>(pawn)->Value.Rotation });
            if (TurnsOntoTheWall && TicksSinceStanding() == kTurnedAtTick)
                Say("verb entity.gravity.set target=@me up=1,0,0");
            if (TurnsOntoTheWall && TicksSinceStanding() == kSetBackAtTick)
                Say("verb entity.gravity.set target=@me up=0,1,0");
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = TicksSinceStanding() >= kWalksFromTick && TicksSinceStanding() < kStopsAtTick,
                                    .Jump = TicksSinceStanding() >= kJumpsAtTick && TicksSinceStanding() < kJumpsAtTick + 4 });
            const bool looks = LooksAbout && TicksSinceStanding() >= kWalksFromTick && TicksSinceStanding() < kStopsAtTick;
            ctx.Input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::RightX)] = looks ? 0.6f : 0.0f;
            ctx.Input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::RightY)] = looks ? 0.2f : 0.0f;
            if (TicksSinceStanding() >= kEndsAtTick || ++Frames > 60000)
                Host->RequestExit();
        }

        // As a window would draw it.
        void EndFrame(EndFrameContext& ctx)
        {
            if (!LooksAbout || TicksSinceStanding() < kWalksFromTick || TicksSinceStanding() >= kSetBackAtTick)
                return;
            const PresentedFrame& frame = PublishPresentedFrame(ctx.Entities, ctx.Runtime.GetSimulationClock(), ctx.Presentation,
                                                                RenderExtent{ 1280, 720 }, ctx.Partitions);
            if (!frame.Valid)
                return;
            const Transform3f& placed = frame.Placed;
            const Vec3d up = GravityOf(ctx.Entities, LocalControlSubjectOf(ctx.Entities)).Up;
            const Vec3d aimed = Moments.back().Aimed;
            ViewOffAim = std::max(ViewOffAim, (placed.Rotation.RotateVector(Vec3d::Forward()) - aimed).Magnitude());
            EXPECT_NEAR(placed.Rotation.RotateVector(Vec3d::Right()).Dot(up), 0.0f, 1.0e-3f) << "level to who looks";
            ++ViewsDrawn;
        }

        [[nodiscard]] int TicksSinceStanding() const { return static_cast<int>(Moments.size()); }
    };

    std::vector<Moment> TurnedWalk(int workers)
    {
        std::vector<Moment> moments;
        RunFpsLevel<GravityProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "portal_demo" }, kFramesPerSecond, [](GravityProbe&) {},
            [&](const GravityProbe& probe) { moments = probe.Moments; }, workers);
        return moments;
    }
}

TEST(FpsGravity, SetFromTheConsoleThePawnWalksAndJumpsOnAWallAndComesBack)
{
    const std::vector<Moment> moments = TurnedWalk(0);
    ASSERT_GE(moments.size(), static_cast<std::size_t>(kEndsAtTick));
    const Vec3d wallUp(1.0f, 0.0f, 0.0f);

    const Moment& fallen = moments[kWalksFromTick - 1];
    EXPECT_EQ(fallen.Up, wallUp);
    EXPECT_EQ(fallen.Support, SupportKind::Stable) << "it fell to the wall";
    EXPECT_LT(fallen.Position.X, moments[kTurnedAtTick - 1].Position.X - 0.5f);

    const Moment& walked = moments[kJumpsAtTick - 1];
    const Vec3d way = walked.Position - fallen.Position;
    EXPECT_GT((way - wallUp * way.Dot(wallUp)).Magnitude(), 1.0f) << "it walked along the wall";
    EXPECT_NEAR(way.X, 0.0f, 0.05f) << "and stayed on it";

    float highest = 0.0f;
    for (int tick = kJumpsAtTick; tick < kStopsAtTick; ++tick)
        highest = std::max(highest, moments[static_cast<std::size_t>(tick)].Position.X - walked.Position.X);
    EXPECT_GT(highest, 0.4f) << "it jumped off the wall";

    const Moment& stopped = moments[kSetBackAtTick - 1];
    EXPECT_EQ(stopped.Support, SupportKind::Stable) << "it landed back on it";
    EXPECT_LT(stopped.Velocity.Magnitude(), 0.05f);

    const Moment& back = moments.back();
    EXPECT_EQ(back.Up, Vec3d::Up());
    EXPECT_EQ(back.Support, SupportKind::Stable);
    EXPECT_NEAR(back.Position.Y, moments[kTurnedAtTick - 1].Position.Y, 0.05f) << "on the floor it began on";
}

TEST(FpsGravity, OnAWallEveryTickIsTheSameWhateverTheWorkerCount)
{
    const std::vector<Moment> serial = TurnedWalk(0);
    const std::vector<Moment> parallel = TurnedWalk(3);
    ASSERT_GE(serial.size(), static_cast<std::size_t>(kEndsAtTick));
    ASSERT_GE(parallel.size(), static_cast<std::size_t>(kEndsAtTick));
    for (int tick = 0; tick < kEndsAtTick; ++tick)
        ASSERT_EQ(HashOf(serial[static_cast<std::size_t>(tick)]), HashOf(parallel[static_cast<std::size_t>(tick)]))
            << "tick " << tick;
}

namespace
{
    struct LookedAbout
    {
        std::vector<Moment> Moments;
        float ViewOffAim = 0.0f;
        int ViewsDrawn = 0;
    };

    LookedAbout LookAboutAsItWalks(bool onTheWall, int workers)
    {
        LookedAbout seen;
        RunFpsLevel<GravityProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "portal_demo" }, kFramesPerSecond,
            [&](GravityProbe& probe) {
                probe.TurnsOntoTheWall = onTheWall;
                probe.LooksAbout = true;
            },
            [&](const GravityProbe& probe) { seen = { probe.Moments, probe.ViewOffAim, probe.ViewsDrawn }; }, workers);
        return seen;
    }
}

TEST(FpsGravity, OnAWallTheSameKeysAndStickLookAimFaceAndWalkAsOnTheFloor)
{
    const LookedAbout floor = LookAboutAsItWalks(false, 0);
    const LookedAbout wall = LookAboutAsItWalks(true, 0);
    ASSERT_GE(floor.Moments.size(), static_cast<std::size_t>(kEndsAtTick));
    ASSERT_GE(wall.Moments.size(), static_cast<std::size_t>(kEndsAtTick));
    const GravityFrame onTheWall{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f))) };
    ASSERT_EQ(wall.Moments[kWalksFromTick].Up, UpOf(onTheWall));
    ASSERT_GT(std::abs(floor.Moments[kJumpsAtTick].Look.Yaw - floor.Moments[kWalksFromTick].Look.Yaw), 0.3f);
    // Up to the jump, before either has met anything the other has not.
    for (int tick = kWalksFromTick; tick < kJumpsAtTick; ++tick)
    {
        SCOPED_TRACE(tick);
        const Moment& a = wall.Moments[static_cast<std::size_t>(tick)];
        const Moment& b = floor.Moments[static_cast<std::size_t>(tick)];
        ASSERT_NEAR(a.Look.Yaw, b.Look.Yaw, 1.0e-4f);
        ASSERT_NEAR(a.Look.Pitch, b.Look.Pitch, 1.0e-4f);
        ASSERT_LT((a.Wish - b.Wish).Magnitude(), 1.0e-4f);
        ASSERT_LT((WorldToFrame(onTheWall, a.Aimed) - b.Aimed).Magnitude(), 1.0e-4f);
        ASSERT_LT(AngleBetween(WorldToFrame(onTheWall, a.Body), b.Body), 1.0e-4f);
        ASSERT_LT((WorldToFrame(onTheWall, a.Velocity) - b.Velocity).Magnitude(), 0.01f);
    }
    EXPECT_GT(wall.ViewsDrawn, 100);
    EXPECT_LT(wall.ViewOffAim, 0.05f) << "within what a frame's look input is ahead of the last tick's";
}

TEST(FpsGravity, LookingAboutOnAWallIsTheSameEveryTickWhateverTheWorkerCount)
{
    const std::vector<Moment> serial = LookAboutAsItWalks(true, 0).Moments;
    const std::vector<Moment> parallel = LookAboutAsItWalks(true, 3).Moments;
    ASSERT_GE(serial.size(), static_cast<std::size_t>(kEndsAtTick));
    ASSERT_GE(parallel.size(), static_cast<std::size_t>(kEndsAtTick));
    for (int tick = 0; tick < kEndsAtTick; ++tick)
        ASSERT_EQ(HashOf(serial[static_cast<std::size_t>(tick)]), HashOf(parallel[static_cast<std::size_t>(tick)]))
            << "tick " << tick;
}

namespace
{
    // Asks the pawn kit where a new player would stand once the level's start says another way is down.
    struct StartProbe
    {
        Engine* Host = nullptr;
        std::optional<ParticipantBodySpawnRequest> OnTheFloor;
        std::optional<ParticipantBodySpawnRequest> OnTheWall;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId player = LocalParticipantOf(world);
            if (!LocalControlSubjectOf(world).IsValid() && ++Frames < 60000)
                return;
            PawnKit& pawns = *Host->Schedule().Get<PawnSettlementSystem>()->Kit;
            const std::optional<ArrivalPointPlace> start = FindPlayerStarts(world).First;
            if (start)
            {
                OnTheFloor = pawns.ChooseSpawn(world, player);
                world.AddComponent<GravityFrame>(start->Entity, GravityFrame{});
                EXPECT_TRUE(SetGravityFrame(world, start->Entity, Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)),
                                            { "test" }));
                OnTheWall = pawns.ChooseSpawn(world, player);
            }
            Host->RequestExit();
        }
    };
}

TEST(FpsGravity, AStartOnAWallGivesANewPlayerItsPlaceItsTurnAndItsGravity)
{
    RunFpsLevel<StartProbe>(
        LevelReference{ .Kind = LevelKind::World, .Name = "momentum" }, kFramesPerSecond, [](StartProbe&) {},
        [](const StartProbe& probe) {
            ASSERT_TRUE(probe.OnTheFloor && probe.OnTheWall);
            EXPECT_TRUE(TurnsNothing(probe.OnTheFloor->Frame));
            EXPECT_EQ(probe.OnTheFloor->Root.Rotation, Quatf::Identity());
            EXPECT_EQ(UpOf(probe.OnTheWall->Frame), Vec3d(1.0f, 0.0f, 0.0f));
            EXPECT_EQ(probe.OnTheWall->Root.Rotation, Quatf::Identity()) << "as the start is turned; the spawn stands the body";
            EXPECT_EQ(probe.OnTheWall->Root.Position, probe.OnTheFloor->Root.Position);
        });
}

namespace
{
    // Turns the level's start onto a wall, lets the player's body go, and sees the one it gets instead.
    struct NewBodyProbe
    {
        static constexpr float kFaces = 0.7f;

        Engine* Host = nullptr;
        GravityFrame OnTheWall{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f))) };
        EntityId First;
        std::optional<LookOrientation> Look;
        Vec3d BodyUp;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId body = LocalControlSubjectOf(world);
            if (++Frames > 60000)
                Host->RequestExit();
            if (!body.IsValid() || body == First)
                return;
            if (First.IsValid())
            {
                Look = LookOf(world, body);
                BodyUp = world.TryGet<LocalTransform>(body)->Value.Rotation.RotateVector(Vec3d::Up());
                Host->RequestExit();
                return;
            }
            First = body;
            const EntityId start = FindPlayerStarts(world).First.value().Entity;
            world.TryGet<LocalTransform>(start)->Value.Rotation = StandingRotation(OnTheWall, kFaces);
            world.AddComponent<GravityFrame>(start, OnTheWall);
            const EntityId player = LocalParticipantOf(world);
            EXPECT_TRUE(Host->ReleaseParticipantBody(player).Released);
            (void)Host->RequestParticipantBody(player);
        }
    };
}

TEST(FpsGravity, ANewPlayerFacesTheWayAStartOnAWallIsTurned)
{
    RunFpsLevel<NewBodyProbe>(
        LevelReference{ .Kind = LevelKind::World, .Name = "momentum" }, kFramesPerSecond, [](NewBodyProbe&) {},
        [](const NewBodyProbe& probe) {
            ASSERT_TRUE(probe.Look.has_value()) << "no second body came";
            EXPECT_NEAR(probe.Look->Yaw, NewBodyProbe::kFaces, 1.0e-4f);
            EXPECT_LT((probe.BodyUp - UpOf(probe.OnTheWall)).Magnitude(), 1.0e-4f);
        });
}
#endif
