#include "FpsLevelRun.h"

#include <abilities/AbilityCueLog.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityWrappingCount.h>
#include <abilities/CuePresentationLibrary.h>
#include <app/EngineSchedule.h>
#include <components/CameraComponent.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <input/InputControl.h>
#include <input/InputFrame.h>
#include <math/Quat.h>
#include <participant/LocalControl.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <numbers>
#include <vector>

//=============================================================================
// The FPS template's test gun, played in the portal demo world through its real
// module and input path: left mouse runs the pawn's granted bolt ability, which
// launches the bolt prefab through projectile.launch. Everything it does is the
// template's data.
//=============================================================================
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsTemplateFire, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    constexpr double kFramesPerSecond = 240.0;
    // Past this a run has stalled: a minute of frames.
    constexpr int kFrameLimit = 60 * 240;
    constexpr int kSettleTicks = 60;
    constexpr int kCooldownTicks = 12;
    constexpr double kBoltRadius = 0.05;
    constexpr double kBoltSpeed = 8.0;
    // Longer than a bolt's eight-second life.
    constexpr int kFlightTicks = 540;

    enum class Trigger : std::uint8_t
    {
        // Down for the whole stretch.
        Hold,
        // Down four ticks, up four, for the whole stretch: each edge spans several frames.
        Tap,
    };

    struct Launched
    {
        EntityId Bolt;
        std::uint64_t Tick = 0;
        Vec3d At = Vec3d::Zero();
        Vec3d Eye = Vec3d::Zero();
        Vec3d Aim = Vec3d::Forward();
    };

    // Waits for the pawn, lets it settle, works the trigger for `Stretch` ticks
    // and watches every bolt it fires until it stops.
    struct FireProbe
    {
        Engine* Host = nullptr;
        Trigger Pattern = Trigger::Hold;
        int Stretch = 3;
        // Radians; the pawn is held to this look from the moment it lands.
        float Yaw = 0.0f;
        float Pitch = 0.0f;

        EntityId Pawn;
        int TicksWithPawn = 0;
        bool Down = false;
        std::vector<Launched> Bolts;
        std::vector<ProjectileStop> Stops;
        std::vector<AbilityCueEntry> ImpactCues;
        std::uint16_t CuesSeenUpTo = 0;
        int Frames = 0;
        bool Finished = false;

        [[nodiscard]] int FiringTick() const { return TicksWithPawn - kSettleTicks; }

        void FixedLogic(FixedLogicContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn))
                return;
            Pawn = pawn;
            ++TicksWithPawn;
            if (LookOrientation* look = world.TryGet<LookOrientation>(pawn))
            {
                look->Yaw = Yaw;
                look->Pitch = Pitch;
            }

            const int firing = FiringTick();
            Down = firing >= 0 && firing < Stretch && (Pattern != Trigger::Tap || (firing / 4) % 2 == 0);

            Watch(world);
            if (firing > Stretch + kFlightTicks)
            {
                Finished = true;
                Host->RequestExit();
            }
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            static const InputControl mouseLeft = *ParseInputControl("mouse.left");
            ctx.Input.SetButton(mouseLeft, Down);
            if (++Frames > kFrameLimit)
                Host->RequestExit();
        }

        void Watch(World& world)
        {
            world.ForEachComponent<ProjectileFlight>([&](EntityId bolt, const ProjectileFlight& flight) {
                if (flight.Instigator != Pawn)
                    return;
                for (const Launched& seen : Bolts)
                    if (seen.Bolt == bolt)
                        return;
                const Vec3d pawnAt = world.TryGet<LocalTransform>(Pawn)->Value.Position;
                const LookOrientation& look = *world.TryGet<LookOrientation>(Pawn);
                Bolts.push_back(Launched{
                    .Bolt = bolt,
                    .Tick = flight.LaunchTick,
                    .At = world.TryGet<LocalTransform>(bolt)->Value.Position,
                    .Eye = pawnAt + CameraOffset(world),
                    .Aim = Quatf::FromPitchYawRoll(look.Pitch, look.Yaw, 0.0f).RotateVector(Vec3d::Forward()) });
            });
            if (const ProjectileStops* stops = world.TryGetResource<ProjectileStops>())
                for (const ProjectileStop& stop : stops->Entries)
                    for (const Launched& seen : Bolts)
                        if (seen.Bolt == stop.Projectile)
                            Stops.push_back(stop);
            if (const AbilityCueLog* log = world.TryGet<AbilityCueLog>(Pawn))
            {
                const GameplayTagId impact = world.GetResource<GameplayTagRegistry>().FindTag("cue.bolt.impact");
                for (const AbilityCueEntry& entry : log->Entries)
                    if (entry.Seq != 0 && AbilityCountAfter(entry.Seq, CuesSeenUpTo) && entry.Cue == impact)
                        ImpactCues.push_back(entry);
                CuesSeenUpTo = static_cast<std::uint16_t>(log->NextSeq - 1);
            }
        }

        // The pawn's eye: where its camera child sits.
        [[nodiscard]] Vec3d CameraOffset(const World& world) const
        {
            Vec3d offset = Vec3d::Zero();
            world.ForEachComponent<CameraComponent>([&](EntityId camera, const CameraComponent&) {
                const Parent* parent = world.TryGet<Parent>(camera);
                if (parent != nullptr && parent->Entity == Pawn)
                    offset = world.TryGet<LocalTransform>(camera)->Value.Position;
            });
            return offset;
        }
    };

    FireProbe Fire(Trigger pattern, int stretch, float yaw = 0.0f, float pitch = 0.0f)
    {
        FireProbe seen;
        RunFpsLevel<FireProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "portal_demo" }, kFramesPerSecond,
            [&](FireProbe& probe) {
                probe.Pattern = pattern;
                probe.Stretch = stretch;
                probe.Yaw = yaw;
                probe.Pitch = pitch;
            },
            [&](const FireProbe& probe) { seen = probe; });
        EXPECT_TRUE(seen.Finished) << "the run ended before the bolts were watched down";
        return seen;
    }

    // Looking a little downward, whichever sign the look's pitch takes for it.
    [[nodiscard]] float PitchDownBy(float radians)
    {
        const Vec3d down = Quatf::FromPitchYawRoll(radians, 0.0f, 0.0f).RotateVector(Vec3d::Forward());
        return down.Y < 0.0f ? radians : -radians;
    }

    [[nodiscard]] double DistanceFromRay(const Vec3d& point, const Vec3d& origin, const Vec3d& direction)
    {
        const Vec3d offset = point - origin;
        return (offset - direction * offset.Dot(direction)).Magnitude();
    }
}

TEST(FpsTemplateFire, PressingFireLaunchesOneBoltFromTheEyeAlongTheAimThatStrikesAWall)
{
    // South from the start, dipping enough to meet the low courtyard wall 20 m off.
    const FireProbe seen = Fire(Trigger::Hold, 3, std::numbers::pi_v<float>, PitchDownBy(0.06f));
    ASSERT_EQ(seen.Bolts.size(), 1u) << "one press launches one bolt";
    const Launched& bolt = seen.Bolts.front();

    // Seen within a tick or two of flight from where it left.
    const Vec3d aim = bolt.Aim.Normalized();
    EXPECT_LT(DistanceFromRay(bolt.At, bolt.Eye, aim), 0.01) << "the bolt left from somewhere other than the eye";
    const double along = (bolt.At - bolt.Eye).Dot(aim);
    EXPECT_GE(along, 0.0) << "the bolt went the other way";
    EXPECT_LT(along, 2.0 * kBoltSpeed / 60.0 + 0.01) << "the bolt did not start at the eye";

    ASSERT_EQ(seen.Stops.size(), 1u) << "the bolt never stopped";
    const ProjectileStop& stop = seen.Stops.front();
    EXPECT_EQ(stop.Kind, ProjectileStopKind::Level) << "the bolt did not stop against the wall";
    EXPECT_NEAR(stop.Point.Z, 20.0, 0.2) << "the bolt stopped short of the south wall's face, or past it";

    ASSERT_EQ(seen.ImpactCues.size(), 1u) << "the strike made no impact cue to present";
    EXPECT_LT((seen.ImpactCues.front().Point - stop.Point).Magnitude(), kBoltRadius + 0.001)
        << "the impact was presented somewhere other than where the bolt met the wall";
}

// The reason the gun exists: shooting through a spatial portal by hand.
TEST(FpsTemplateFire, ABoltFiredIntoTheRoomArchStrikesTheRoomBeyondIt)
{
    // North from the start, level, through the room arch's aperture 8 m off.
    const FireProbe seen = Fire(Trigger::Hold, 3);
    ASSERT_EQ(seen.Bolts.size(), 1u);
    ASSERT_EQ(seen.Stops.size(), 1u) << "the bolt never stopped";
    const ProjectileStop& stop = seen.Stops.front();
    EXPECT_EQ(stop.Kind, ProjectileStopKind::Level);
    EXPECT_GT(stop.Point.X, 150.0) << "the bolt stopped in the courtyard at (" << stop.Point.X << ", "
                                   << stop.Point.Y << ", " << stop.Point.Z << "), not in the room 200 m east";
}

TEST(FpsTemplateFire, HoldingFireRepeatsOncePerCooldown)
{
    // Four whole cooldowns and most of a fifth.
    const FireProbe seen = Fire(Trigger::Hold, 4 * kCooldownTicks + 6);
    ASSERT_EQ(seen.Bolts.size(), 5u);
    for (std::size_t i = 1; i < seen.Bolts.size(); ++i)
        EXPECT_EQ(seen.Bolts[i].Tick - seen.Bolts[i - 1].Tick, static_cast<std::uint64_t>(kCooldownTicks))
            << "between bolts " << i - 1 << " and " << i;
}

TEST(FpsTemplateFire, TappingFireFasterThanTheCooldownFiresNoFaster)
{
    // Eight presses, eight ticks apart: faster than the twelve-tick cooldown.
    const FireProbe seen = Fire(Trigger::Tap, 60);
    ASSERT_GE(seen.Bolts.size(), 4u) << "tapping stopped firing";
    EXPECT_LE(seen.Bolts.size(), 5u);
    for (std::size_t i = 1; i < seen.Bolts.size(); ++i)
        EXPECT_GE(seen.Bolts[i].Tick - seen.Bolts[i - 1].Tick, static_cast<std::uint64_t>(kCooldownTicks))
            << "between bolts " << i - 1 << " and " << i;
}

// What the bolt is made of, resolved when the template's content is published:
// the ability defined rather than reserved, its prefab a projectile, its impact
// presented, and the pawn granted it.
namespace
{
    struct ContentProbe
    {
        Engine* Host = nullptr;
        bool AbilityDefined = false;
        // Metres per second, asked before anything has launched one.
        float BoltSpeed = 0.0f;
        std::size_t ImpactPresentations = 0;
        // How many marks each surface row of the impact leaves.
        std::vector<std::size_t> MarksBySurface;
        std::size_t PawnGrants = 0;
        int FramesWithPawn = 0;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            if (++Frames > kFrameLimit)
                Host->RequestExit();
            World& world = ctx.Entities;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn))
                return;
            const AbilityRegistry& abilities = world.GetResource<AbilityRegistry>();
            AbilityDefined = abilities.Get(abilities.Find("asset://abilities/bolt.sdata")) != nullptr;
            if (const ProjectileSystem* projectiles = Host->Schedule().Get<ProjectileSystem>())
                if (const std::optional<Projectile> bolt =
                        projectiles->AuthoredOf(projectiles->PrefabOf("asset://prefabs/bolt.smap")))
                    BoltSpeed = bolt->Speed;
            const GameplayTagId impact = world.GetResource<GameplayTagRegistry>().FindTag("cue.bolt.impact");
            const CuePresentationLibrary::Presentation* presented =
                world.GetResource<CuePresentationLibrary>().Find(impact);
            ImpactPresentations = presented != nullptr ? presented->Once.size() : 0;
            MarksBySurface.clear();
            if (presented != nullptr && presented->BySurface.size() == 1)
                for (const CuePresentationLibrary::SurfaceRow& row : presented->BySurface.front())
                    MarksBySurface.push_back(row.Once.size());
            PawnGrants = AbilityGrantsOf(world, pawn).size();
            if (++FramesWithPawn == 10)
                Host->RequestExit();
        }
    };
}

TEST(FpsTemplateFire, TheBoltAndEverythingItNamesIsDeclaredWithTheContent)
{
    ContentProbe seen;
    RunFpsLevel<ContentProbe>(LevelReference{ .Kind = LevelKind::World, .Name = "portal_demo" }, kFramesPerSecond,
                              [](ContentProbe&) {}, [&](const ContentProbe& probe) { seen = probe; });
    ASSERT_GT(seen.FramesWithPawn, 0) << "the pawn never landed";
    EXPECT_TRUE(seen.AbilityDefined) << "the bolt ability did not resolve; its prefab or effect is missing";
    EXPECT_FLOAT_EQ(seen.BoltSpeed, 8.0f) << "the bolt prefab is not a projectile this build has";
    EXPECT_EQ(seen.ImpactPresentations, 1u) << "nothing presents the bolt's impact";
    EXPECT_EQ(seen.MarksBySurface, (std::vector<std::size_t>{ 1, 1 })) << "metal and everything else each take a mark";
    EXPECT_EQ(seen.PawnGrants, 1u) << "the pawn is not granted the bolt";
}
#endif
