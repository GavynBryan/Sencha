#include "FpsApproachWalk.h"

#include "../physics/LimbedBody.h"
#include "../support/AngleBetween.h"

#include <app/VocabularyCommands.h>
#include <camera/CameraRightingState.h>
#include <camera/PresentedFrame.h>
#include <controller/LookOrientation.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/MovementIntent.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
#include <world/GravityFrame.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationPose.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

// docs/zone/links.md, "Carrying gravity": in at an upright doorway and on along a wall, then back to the floor by a
// second link, through the template's real module and input path.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsCarriedDoorway, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr const char* kWorld = "carried_doorway";
    constexpr float kStanding = 0.92f;
    constexpr float kEastWall = 10.0f;
    const Vec3d kOffTheEastWall(-1.0f, 0.0f, 0.0f);

    // What the player does, each until the next: the first link leads onto the wall and the second back to the floor.
    enum class Act : std::uint8_t
    {
        StandAtFirst,
        WalkIn,
        WalkUpTheWall,
        StandOnTheWall,
        Jump,
        Land,
        WalkBack,
        WalkOut,
        StandAtLast,
        Done,
    };

    constexpr int kStandTicks = 60;
    constexpr int kWalkTicks = 40;
    constexpr int kJumpTicks = 4;
    constexpr int kLandTicks = 90;

    struct Moment
    {
        Act During = Act::StandAtFirst;
        std::uint32_t Serial = 0;
        Vec3d Position;
        Vec3d Velocity;
        Quatf Body;
        GravityFrame Frame;
        SupportKind Support = SupportKind::None;
        AimAngles Look;
        Vec3d Wish;
    };

    std::uint64_t HashOf(const Moment& moment)
    {
        std::uint64_t hash = 14695981039346656037ull;
        const auto add = [&](float value) { hash = (hash ^ std::bit_cast<std::uint32_t>(value)) * 1099511628211ull; };
        for (const Vec3d& value : { moment.Position, moment.Velocity, moment.Wish })
            for (const float component : { value.X, value.Y, value.Z })
                add(component);
        for (const Quatf& value : { moment.Body, moment.Frame.Rotation })
            for (const float component : { value.X, value.Y, value.Z, value.W })
                add(component);
        add(moment.Look.Yaw);
        add(moment.Look.Pitch);
        return (hash ^ static_cast<std::uint64_t>(moment.Support)) * 1099511628211ull;
    }

    // A frame as a window would draw it, in the axes of the player as they are drawn standing.
    struct SeenFrame
    {
        std::uint32_t Serial = 0;
        Quatf View;
        // From where the frame before saw from, that carried through any link gone through between.
        float EyeMoved = 0.0f;
        bool Leaning = false;
    };

    // A shot of the test gun in the air, as one tick left it.
    struct ShotInTheAir
    {
        EntityId Shot;
        std::uint32_t Links = 0;
        std::uint32_t ShooterLinks = 0;
        Vec3d Position;
        GravityFrame Frame;
        GravityFrame ShootersFrame;
    };

    struct CarriedProbe
    {
        Engine* Host = nullptr;
        // Goes round holding forward and nothing else, until this many links are behind it; zero plays the acts.
        std::uint32_t LinksToGoRound = 0;
        bool HoldsTheTrigger = false;
        std::vector<Moment> Moments;
        std::vector<std::vector<ShotInTheAir>> ShotsEachTick;
        std::vector<SeenFrame> Seen;
        Act Now = Act::StandAtFirst;
        int TicksInAct = 0;
        int Frames = 0;
        std::vector<GravityFrame> FrameAtSerial{ GravityFrame{} };
        Transform3f LastView;

        void Play(std::uint32_t serial)
        {
            ++TicksInAct;
            const auto after = [&](int ticks) { return TicksInAct >= ticks; };
            const auto next = [&](bool done) {
                if (!done)
                    return;
                Now = static_cast<Act>(static_cast<int>(Now) + 1);
                TicksInAct = 0;
            };
            switch (Now)
            {
            case Act::StandAtFirst: return next(after(kStandTicks));
            case Act::WalkIn: return next(serial == 1);
            case Act::WalkUpTheWall: return next(after(kWalkTicks));
            case Act::StandOnTheWall: return next(after(kStandTicks));
            case Act::Jump: return next(after(kJumpTicks));
            case Act::Land: return next(after(kLandTicks));
            case Act::WalkBack: return next(serial == 2);
            case Act::WalkOut: return next(after(kWalkTicks));
            case Act::StandAtLast: return next(after(kStandTicks));
            case Act::Done: return;
            }
        }

        [[nodiscard]] bool WalksNow() const
        {
            return LinksToGoRound > 0 || Now == Act::WalkIn || Now == Act::WalkUpTheWall || Now == Act::WalkBack
                || Now == Act::WalkOut;
        }
        [[nodiscard]] bool IsFinished() const
        {
            return LinksToGoRound > 0 ? FrameAtSerial.size() > LinksToGoRound : Now == Act::Done;
        }

        void PostFixed(PostFixedContext& ctx)
        {
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn) || world.TryGet<KinematicState>(pawn) == nullptr)
                return;
            const SupportKind support = world.TryGet<SupportState>(pawn)->Kind;
            // It is handed over some ticks into its fall, sooner or later as the level loads.
            if (Moments.empty() && support != SupportKind::Stable)
                return;
            if (Moments.empty())
                SerialAtFirst = RelocationSerialOf(world, pawn);
            const std::uint32_t serial = RelocationSerialOf(world, pawn) - SerialAtFirst;
            const LookOrientation& look = *world.TryGet<LookOrientation>(pawn);
            const Transform3f& body = world.TryGet<LocalTransform>(pawn)->Value;
            Moments.push_back({ .During = Now,
                                .Serial = serial,
                                .Position = body.Position,
                                .Velocity = world.TryGet<KinematicState>(pawn)->Velocity,
                                .Body = body.Rotation,
                                .Frame = GravityFrameOf(world, pawn),
                                .Support = support,
                                .Look = { look.Yaw, look.Pitch },
                                .Wish = world.TryGet<MovementIntent>(pawn)->WishDir });
            ShotsEachTick.push_back(ShotsIn(world, pawn, serial));
            if (serial == FrameAtSerial.size())
                FrameAtSerial.push_back(GravityFrameOf(world, pawn));
            Play(serial);
        }

        static std::vector<ShotInTheAir> ShotsIn(const World& world, EntityId shooter, std::uint32_t shooterLinks)
        {
            std::vector<ShotInTheAir> shots;
            world.ForEachComponent<ProjectileMotion>([&](EntityId shot, const ProjectileMotion&) {
                shots.push_back({ .Shot = shot,
                                  .Links = RelocationSerialOf(world, shot),
                                  .ShooterLinks = shooterLinks,
                                  .Position = world.TryGet<LocalTransform>(shot)->Value.Position,
                                  .Frame = GravityFrameOf(world, shot),
                                  .ShootersFrame = GravityFrameOf(world, shooter) });
            });
            return shots;
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = WalksNow() && !Moments.empty(),
                                    .Jump = Now == Act::Jump && LinksToGoRound == 0,
                                    .Fire = HoldsTheTrigger && !Moments.empty() });
            if (IsFinished() || ++Frames > 20000)
                Host->RequestExit();
        }

        void EndFrame(EndFrameContext& ctx)
        {
            if (Moments.empty() || IsFinished())
                return;
            const World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            const PresentedFrame& frame = PublishPresentedFrame(ctx.Entities, ctx.Runtime.GetSimulationClock(),
                                                                ctx.Presentation, RenderExtent{ 1280, 720 }, ctx.Partitions);
            if (!frame.Valid)
                return;
            const std::uint32_t serial =
                PresentationSampleOf(world, pawn, ctx.Presentation.Alpha).Serial - SerialAtFirst;
            const bool wentThrough = !Seen.empty() && serial != Seen.back().Serial;
            const Vec3d from = wentThrough ? ThroughTheLinkInto(world, serial).TransformPoint(LastView.Position)
                                           : LastView.Position;
            Seen.push_back({ .Serial = serial,
                             .View = WorldToFrame(FrameAtSerial.at(serial), frame.Placed.Rotation),
                             .EyeMoved = Seen.empty() ? 0.0f : (frame.Placed.Position - from).Magnitude(),
                             .Leaning = !world.GetResource<CameraRightingState>().LeanFor(frame.Camera).IsSettled() });
            LastView = frame.Placed;
        }

        // The mapping of the link that ended in `serial`: the one onto the wall for an odd one.
        static Transform3f ThroughTheLinkInto(const World& world, std::uint32_t serial)
        {
            for (const ResolvedLink& link : ActiveLinksOf(world))
                if ((std::abs(link.FrameA.Normal.Y) < 0.5f) == (serial % 2 == 1))
                    return link.AToB;
            ADD_FAILURE() << "no link leads there";
            return Transform3f::Identity();
        }

        // At the first of Moments.
        std::uint32_t SerialAtFirst = 0;
    };

    enum class Trigger
    {
        Left,
        Held,
    };

    CarriedProbe WalkedWith(int workers, std::uint32_t linksToGoRound = 0, Trigger trigger = Trigger::Left)
    {
        CarriedProbe seen;
        RunFpsLevel<CarriedProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = kWorld }, kFramesPerSecond,
            [&](CarriedProbe& probe) {
                probe.LinksToGoRound = linksToGoRound;
                probe.HoldsTheTrigger = trigger == Trigger::Held;
            },
            [&](const CarriedProbe& probe) { seen = probe; }, workers);
        return seen;
    }

    constexpr float kCrateHalf = 0.35f;

    EntityId PutCrate(World& world, StoragePartitionId partition, const Transform3f& pose, bool asleep)
    {
        const EntityId crate = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(crate, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(crate, WorldTransform{ pose });
        world.AddComponent<PersistentIdComponent>(crate, PersistentIdComponent{ MintRuntimePersistentId(world) });
        world.AddComponent<Collider>(
            crate, Collider{ CollisionShape::MakeBox(Vec3d(kCrateHalf, kCrateHalf, kCrateHalf)) });
        world.AddComponent<RigidBody>(
            crate, RigidBody{ .Motion = BodyMotion::Dynamic, .Mass = 20.0f, .Asleep = asleep });
        return crate;
    }

    // Jointed to the top of the crate, and of its group.
    constexpr std::array kOnTop{ Limb{ .At = Vec3d(0.0f, 0.5f, 0.0f), .Mass = 2.0f } };

    // The pawn walks a crate that stands before it in at the doorway and some way up the wall, and leaves it there.
    struct PushedCrateProbe
    {
        static constexpr int kPushTicks = 90;
        static constexpr int kLeftTicks = 240;

        Engine* Host = nullptr;
        EntityId Crate;
        std::vector<Transform3f> Poses; // each tick
        Vec3d Up = Vec3d::Up();
        int TicksPastTheDoor = 0;
        int Frames = 0;
        bool HasLimb = false;
        std::optional<LimbedBody> Limbed;
        std::vector<Transform3f> LimbPoses; // each tick
        float WidestJoint = 0.0f;

        void FollowLimb(const World& world)
        {
            const PhysicsBodyLink* const link = world.TryGet<PhysicsBodyLink>(Crate);
            if (!HasLimb || link == nullptr)
                return;
            PhysicsWorld& physics = Host->Schedule().Get<PhysicsStepSystem>()->GetSimulation();
            if (!Limbed)
                Limbed = GiveLimbs(physics, link->Body, kOnTop);
            const BodyTransform pose = physics.GetBodyTransform(Limbed->Limbs[0]);
            LimbPoses.push_back({ pose.Position, pose.Rotation, Vec3d::One() });
            WidestJoint = std::max(WidestJoint, Limbed->WidestJoint(physics));
        }

        void PostFixed(PostFixedContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!Crate.IsValid())
            {
                const SupportState* support =
                    pawn.IsValid() ? std::as_const(world).TryGetIfRegistered<SupportState>(pawn) : nullptr;
                if (support != nullptr && support->Kind == SupportKind::Stable)
                    PutCrateBefore(world, pawn);
                return;
            }
            Poses.push_back(std::as_const(world).TryGet<LocalTransform>(Crate)->Value);
            Up = UpOf(world, Crate);
            FollowLimb(world);
            if (RelocationSerialOf(world, Crate) > 0)
                ++TicksPastTheDoor;
        }

        void PutCrateBefore(World& world, EntityId pawn)
        {
            Transform3f pose = std::as_const(world).TryGet<LocalTransform>(pawn)->Value;
            pose.Position = Vec3d(pose.Position.X, kCrateHalf, pose.Position.Z) + Vec3d::Forward();
            pose.Rotation = Quatf::Identity();
            Crate = PutCrate(world, world.GetEntityPartition(pawn), pose, false);
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = Crate.IsValid() && TicksPastTheDoor < kPushTicks });
            if (TicksPastTheDoor > kPushTicks + kLeftTicks || ++Frames > 20000)
                Host->RequestExit();
        }
    };

    PushedCrateProbe PushedWith(int workers, bool hasLimb = false)
    {
        PushedCrateProbe seen;
        RunFpsLevel<PushedCrateProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = kWorld }, kFramesPerSecond,
            [&](PushedCrateProbe& probe) { probe.HasLimb = hasLimb; },
            [&](const PushedCrateProbe& probe) { seen = probe; }, workers);
        return seen;
    }

    // The pawn walks in and some way up the wall, takes up a crate that lies there, holds it, and lets it go. The crate
    // is asleep on the wall with no gravity of its own, as if somebody had put it there.
    struct CarriedCrateProbe
    {
        static constexpr int kWalkedTicks = 60;
        static constexpr int kStoodTicks = kWalkedTicks + 60;
        static constexpr int kTakeTick = kStoodTicks + 3;
        static constexpr int kDropTick = kTakeTick + 120;
        static constexpr int kLastTick = kDropTick + 120;

        Engine* Host = nullptr;
        EntityId Crate;
        std::vector<Transform3f> Poses; // each tick since the crate is there
        Transform3f AsHeld;
        Vec3d UpAsHeld;
        Vec3d UpAtLast;
        int TicksPastTheDoor = 0;
        int Frames = 0;

        void PostFixed(PostFixedContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || FallsAsTheWorldDoes(world, pawn))
                return;
            ++TicksPastTheDoor;
            if (TicksPastTheDoor == kStoodTicks)
            {
                const Transform3f before(Vec3d(0.0f, kCrateHalf - kStanding, -1.4f), Quatf::Identity(), Vec3d::One());
                Crate = PutCrate(world, world.GetEntityPartition(pawn),
                                 std::as_const(world).TryGet<LocalTransform>(pawn)->Value * before, true);
            }
            if (TicksPastTheDoor == kTakeTick)
            {
                const PersistentEntityId crate = std::as_const(world).TryGet<PersistentIdComponent>(Crate)->Id;
                Run({ "carry.take", "carrier=@me", "body=" + PersistentEntityIdToString(crate) });
            }
            if (!Crate.IsValid())
                return;
            Poses.push_back(std::as_const(world).TryGet<LocalTransform>(Crate)->Value);
            UpAtLast = UpOf(world, Crate);
            if (TicksPastTheDoor == kDropTick)
            {
                AsHeld = Poses.back();
                UpAsHeld = UpAtLast;
                Run({ "carry.drop", "carrier=@me" });
            }
        }

        void Run(const std::vector<std::string>& verb)
        {
            const ConsoleResult answer = RunVerbCommand({ .Entities = Host->World().Entities(),
                                                          .Verbs = Host->TryVerbs(),
                                                          .Queries = Host->TryAuthoredQueries() },
                                                        verb);
            EXPECT_TRUE(answer.Succeeded())
                << verb.front() << ": " << (answer.Output.empty() ? "" : answer.Output[0].Text);
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{ .Forward = TicksPastTheDoor < kWalkedTicks });
            if (TicksPastTheDoor > kLastTick || ++Frames > 20000)
                Host->RequestExit();
        }
    };

    CarriedCrateProbe CarriedWith(int workers)
    {
        CarriedCrateProbe seen;
        RunFpsLevel<CarriedCrateProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = kWorld }, kFramesPerSecond, [](CarriedCrateProbe&) {},
            [&](const CarriedCrateProbe& probe) { seen = probe; }, workers);
        return seen;
    }

    void ExpectSamePoses(const std::vector<Transform3f>& serial, const std::vector<Transform3f>& parallel)
    {
        ASSERT_EQ(serial.size(), parallel.size());
        for (std::size_t tick = 0; tick < serial.size(); ++tick)
        {
            ASSERT_EQ(serial[tick].Position, parallel[tick].Position) << "tick " << tick;
            ASSERT_EQ(serial[tick].Rotation, parallel[tick].Rotation) << "tick " << tick;
        }
    }

    std::vector<Moment> During(const std::vector<Moment>& moments, Act act)
    {
        std::vector<Moment> found;
        std::ranges::copy_if(moments, std::back_inserter(found), [&](const Moment& moment) { return moment.During == act; });
        return found;
    }

    float HeightOffTheWall(const Moment& moment) { return kEastWall - moment.Position.X; }
}

TEST(FpsCarriedDoorway, ItWalksOntoTheWallJumpsAndLandsThereAndWalksBackToTheFloor)
{
    const std::vector<Moment> moments = WalkedWith(0).Moments;
    ASSERT_FALSE(moments.empty());
    ASSERT_EQ(moments.back().Serial, 2u);

    const std::vector<Moment> up = During(moments, Act::WalkUpTheWall);
    EXPECT_NEAR(HeightOffTheWall(up.back()), kStanding, 0.03f) << "on the wall";
    EXPECT_EQ(up.back().Support, SupportKind::Stable);
    EXPECT_GT(up.back().Position.Y - up.front().Position.Y, 2.0f) << "up it, which is onwards";
    EXPECT_NEAR(up.back().Position.Z, up.front().Position.Z, 0.05f);
    for (const Moment& moment : moments)
    {
        ASSERT_EQ(UpOf(moment.Frame), moment.Serial == 1 ? kOffTheEastWall : Vec3d::Up());
    }

    const std::vector<Moment> stood = During(moments, Act::StandOnTheWall);
    EXPECT_LT((stood.back().Position - stood[stood.size() - 20].Position).Magnitude(), 1.0e-3f) << "it stays where it stops";

    const std::vector<Moment> landing = During(moments, Act::Land);
    const auto highest = std::ranges::max_element(landing, {}, HeightOffTheWall);
    EXPECT_GT(HeightOffTheWall(*highest), kStanding + 0.4f) << "it jumps off the wall";
    EXPECT_EQ(landing.back().Support, SupportKind::Stable);
    EXPECT_NEAR(HeightOffTheWall(landing.back()), kStanding, 0.03f) << "and lands on it";

    const Moment& last = moments.back();
    EXPECT_TRUE(SameFrameBytes(last.Frame, moments.front().Frame)) << "the World's again, to the byte";
    EXPECT_EQ(last.Support, SupportKind::Stable);
    EXPECT_NEAR(last.Position.Y, moments.front().Position.Y, 0.01f) << "on the floor";
}

TEST(FpsCarriedDoorway, NothingThePlayerSeesOrHoldsTurnsLeansOrJumps)
{
    const CarriedProbe run = WalkedWith(0);
    const Moment& first = run.Moments.front();
    for (const Moment& moment : run.Moments)
    {
        ASSERT_EQ(moment.Look.Yaw, first.Look.Yaw);
        ASSERT_EQ(moment.Look.Pitch, first.Look.Pitch);
        ASSERT_LT(AngleBetween(WorldToFrame(moment.Frame, moment.Body), first.Body), 1.0e-3f);
    }
    ASSERT_GT(run.Seen.size(), 1000u);
    ASSERT_EQ(run.Seen.back().Serial, 2u);
    // A walk's metres in a frame, and what putting a centre past the exit's plane adds in one tick.
    constexpr float kFastest = 9.0f / static_cast<float>(kFramesPerSecond) + ApertureTolerance::ExitSeparation;
    for (const SeenFrame& frame : run.Seen)
    {
        ASSERT_LT(AngleBetween(frame.View, run.Seen.front().View), 1.0e-3f) << "after " << frame.Serial << " links";
        ASSERT_FALSE(frame.Leaning);
        ASSERT_LT(frame.EyeMoved, kFastest) << "after " << frame.Serial << " links";
    }
}

TEST(FpsCarriedDoorway, EveryTickIsTheSameWhateverTheWorkerCount)
{
    const std::vector<Moment> serial = WalkedWith(0).Moments;
    const std::vector<Moment> parallel = WalkedWith(3).Moments;
    ASSERT_GT(serial.size(), 400u);
    ASSERT_EQ(serial.size(), parallel.size());
    for (std::size_t tick = 0; tick < serial.size(); ++tick)
        ASSERT_EQ(HashOf(serial[tick]), HashOf(parallel[tick])) << "tick " << tick;
}

// The test gun fired all the way: from the floor through the doorway onto the wall, and from the wall.
TEST(FpsCarriedDoorway, ItsShotsFallTheWayItDoesAndEveryTickOfThemIsTheSameWhateverTheWorkerCount)
{
    const auto serial = WalkedWith(0, 0, Trigger::Held).ShotsEachTick;
    const auto parallel = WalkedWith(3, 0, Trigger::Held).ShotsEachTick;
    ASSERT_EQ(serial.size(), parallel.size());
    std::map<EntityId, std::uint32_t> linksItsShooterHadBehindThem;
    int fromTheFloorOntoTheWall = 0;
    int fromTheWall = 0;
    for (std::size_t tick = 0; tick < serial.size(); ++tick)
    {
        SCOPED_TRACE(tick);
        ASSERT_EQ(serial[tick].size(), parallel[tick].size());
        for (std::size_t i = 0; i < serial[tick].size(); ++i)
        {
            const ShotInTheAir& shot = serial[tick][i];
            ASSERT_EQ(shot.Position, parallel[tick][i].Position);
            ASSERT_TRUE(SameFrameBytes(shot.Frame, parallel[tick][i].Frame));
            const std::uint32_t firedFrom =
                linksItsShooterHadBehindThem.try_emplace(shot.Shot, shot.ShooterLinks).first->second;
            if (firedFrom + shot.Links == shot.ShooterLinks)
            {
                ASSERT_EQ(UpOf(shot.Frame), UpOf(shot.ShootersFrame)) << "beside whoever fired it";
            }
            if (firedFrom == 0 && shot.Links == 1)
            {
                ASSERT_EQ(UpOf(shot.Frame), kOffTheEastWall);
                ++fromTheFloorOntoTheWall;
            }
            fromTheWall += firedFrom == 1 && shot.Links == 0 ? 1 : 0;
        }
    }
    EXPECT_GT(fromTheFloorOntoTheWall, 0);
    EXPECT_GT(fromTheWall, 0);
}

TEST(FpsCarriedDoorway, ACratePushedInStaysUpTheWallAndEveryTickIsTheSameWhateverTheWorkerCount)
{
    const PushedCrateProbe serial = PushedWith(0);
    ASSERT_GT(serial.TicksPastTheDoor, PushedCrateProbe::kPushTicks + PushedCrateProbe::kLeftTicks) << "it went in";
    EXPECT_EQ(serial.Up, kOffTheEastWall);
    EXPECT_NEAR(serial.Poses.back().Position.X, kEastWall - kCrateHalf, 0.03f) << "it lies on the wall";
    EXPECT_GT(serial.Poses.back().Position.Y, 1.5f) << "and not at the foot of it";
    EXPECT_LT((serial.Poses.back().Position - serial.Poses[serial.Poses.size() - 30].Position).Magnitude(), 1.0e-3f);

    ExpectSamePoses(serial.Poses, PushedWith(3).Poses);
}

TEST(FpsCarriedDoorway, WhatIsJointedToAPushedCrateGoesWithItAndEveryTickIsTheSameWhateverTheWorkerCount)
{
    const PushedCrateProbe serial = PushedWith(0, true);
    ASSERT_GT(serial.TicksPastTheDoor, PushedCrateProbe::kPushTicks + PushedCrateProbe::kLeftTicks) << "they went in";
    EXPECT_EQ(serial.Up, kOffTheEastWall);
    EXPECT_LT(Vec3d::Distance(serial.LimbPoses.back().Position, serial.Poses.back().Position), 0.6f);
    EXPECT_GT(serial.LimbPoses.back().Position.Y, 1.0f) << "it lies up the wall with the crate";
    EXPECT_LT(serial.WidestJoint, 0.02f);

    const PushedCrateProbe parallel = PushedWith(3, true);
    ExpectSamePoses(serial.Poses, parallel.Poses);
    ExpectSamePoses(serial.LimbPoses, parallel.LimbPoses);
}

TEST(FpsCarriedDoorway, ACrateTakenUpOnTheWallIsHeldOffItAndFallsBackToItAndEveryTickIsTheSameWhateverTheWorkerCount)
{
    const CarriedCrateProbe serial = CarriedWith(0);
    ASSERT_GT(serial.TicksPastTheDoor, CarriedCrateProbe::kLastTick);
    EXPECT_EQ(serial.UpAsHeld, kOffTheEastWall);
    EXPECT_GT(kEastWall - serial.AsHeld.Position.X, 1.0f) << "at eye height above the wall";
    EXPECT_EQ(serial.UpAtLast, kOffTheEastWall);
    EXPECT_NEAR(serial.Poses.back().Position.X, kEastWall - kCrateHalf, 0.03f) << "it lies on the wall";
    EXPECT_NEAR(serial.Poses.back().Position.Y, serial.AsHeld.Position.Y, 0.1f) << "under where it was held";
    ExpectSamePoses(serial.Poses, CarriedWith(3).Poses);
}

// One key, held: in at the doorway, up the wall, in at the ceiling, out over the floor and in again.
TEST(FpsCarriedDoorway, HoldingForwardItGoesRoundAndEveryRoundItsGravityIsTheSame)
{
    const std::vector<GravityFrame> frames = WalkedWith(0, 4).FrameAtSerial;
    ASSERT_EQ(frames.size(), 5u);
    for (std::size_t links = 2; links < frames.size(); ++links)
        EXPECT_TRUE(SameFrameBytes(frames[links], frames[links - 2])) << "after " << links << " links";
    EXPECT_TRUE(TurnsNothing(frames.back()));
}
#endif
