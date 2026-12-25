#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/WorldComponentRegistration.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <numbers>

// An entity walks +X one metre a tick, then crosses at a quarter of the way
// through a tick into a room 100 m away and turned a quarter about up.
namespace
{
    const Transform3f kMapping{ Vec3d(100.0f, 0.0f, 0.0f),
                                Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f), Vec3d::One() };
    constexpr float kCrossedAt = 0.25f;

    bool Near(const Vec3d& a, const Vec3d& b) { return (a - b).Magnitude() < 1e-4f; }

    struct WalkWorld
    {
        World Entities;
        StoragePartitionSet Partitions;
        EntityId Walker;

        WalkWorld()
        {
            ComponentStorageTraits<LocalTransform>::Register(Entities);
            Entities.RegisterComponent<WorldTransformHistory>();
            Entities.RegisterComponent<RelocationSerial>();
            RegisterWorldRelocation(Entities);
            Partitions.Add(StoragePartitionId::Default());
            Walker = Spawn(Vec3d::Zero());
        }

        EntityId Spawn(const Vec3d& position)
        {
            const EntityId entity = Entities.CreateEntity();
            const Transform3f pose{ position, Quatf::Identity(), Vec3d::One() };
            Entities.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            Entities.AddComponent<WorldTransformHistory>(entity, WorldTransformHistory{});
            return entity;
        }

        // What a tick's motion does to both transforms of a root.
        void Step(const Vec3d& by)
        {
            Entities.TryGet<LocalTransform>(Walker)->Value.Position += by;
            Entities.TryGet<WorldTransform>(Walker)->Value.Position += by;
        }

        void Capture() { CaptureWorldTransformHistory(Entities, Partitions, false); }

        // Walks to x = 1, then walks a quarter metre, crosses, and walks on three
        // quarters of a metre the way the mapping turned +X.
        void WalkAndCross()
        {
            Capture();
            Step(Vec3d(1.0f, 0.0f, 0.0f));
            Capture();
            Step(Vec3d(kCrossedAt, 0.0f, 0.0f));
            ASSERT_EQ(RelocateEntity(Entities, Walker,
                                     RigidRelocation{ .Mapping = kMapping, .TickFraction = kCrossedAt })
                          .Outcome,
                      RelocationOutcome::Relocated);
            Step(kMapping.Rotation.RotateVector(Vec3d(1.0f - kCrossedAt, 0.0f, 0.0f)));
        }

        Vec3d PresentedAt(double alpha) const { return PresentationPoseOf(Entities, Walker, alpha).Position; }
    };
}

TEST(TransformHistoryRelocation, AFrameDrawnBeforeTheNextCaptureSeesTheBlendCarriedAcross)
{
    WalkWorld world;
    world.WalkAndCross();

    EXPECT_TRUE(Near(world.PresentedAt(0.0), kMapping.TransformPoint(Vec3d(0.0f, 0.0f, 0.0f))));
    EXPECT_TRUE(Near(world.PresentedAt(1.0), kMapping.TransformPoint(Vec3d(1.0f, 0.0f, 0.0f))));
}

TEST(TransformHistoryRelocation, BeforeTheCrossingFractionItIsDrawnOnTheSideItCameFrom)
{
    WalkWorld world;
    world.WalkAndCross();
    world.Capture();

    EXPECT_TRUE(Near(world.PresentedAt(0.0), Vec3d(1.0f, 0.0f, 0.0f)));
    EXPECT_TRUE(Near(world.PresentedAt(0.125), Vec3d(1.125f, 0.0f, 0.0f)));
}

TEST(TransformHistoryRelocation, AtAndAfterTheCrossingFractionItIsDrawnOnTheFarSide)
{
    WalkWorld world;
    world.WalkAndCross();
    world.Capture();

    EXPECT_TRUE(Near(world.PresentedAt(kCrossedAt), kMapping.TransformPoint(Vec3d(1.25f, 0.0f, 0.0f))));
    EXPECT_TRUE(Near(world.PresentedAt(0.5), kMapping.TransformPoint(Vec3d(1.5f, 0.0f, 0.0f))));
    EXPECT_TRUE(Near(world.PresentedAt(1.0), kMapping.TransformPoint(Vec3d(2.0f, 0.0f, 0.0f))));
    EXPECT_TRUE(PresentationPoseOf(world.Entities, world.Walker, 0.5)
                    .Rotation.NearlyEquals(kMapping.Rotation, 1e-5f));
}

// A consumer keeping its own record of the drawn pose sees the jump in the
// frame the drawn pose crosses, not before it.
TEST(TransformHistoryRelocation, ASampleCarriesTheSerialOfTheSideItIsDrawnOn)
{
    WalkWorld world;
    world.Capture();
    const std::uint32_t before = PresentationSampleOf(world.Entities, world.Walker, 1.0).Serial;
    world.WalkAndCross();
    const std::uint32_t after = RelocationSerialOf(world.Entities, world.Walker);
    ASSERT_NE(after, before);
    EXPECT_EQ(PresentationSampleOf(world.Entities, world.Walker, 0.0).Serial, after)
        << "drawn before the next capture: carried across already";

    world.Capture();
    EXPECT_EQ(PresentationSampleOf(world.Entities, world.Walker, 0.125).Serial, before);
    EXPECT_EQ(PresentationSampleOf(world.Entities, world.Walker, kCrossedAt).Serial, after);
    EXPECT_EQ(PresentationSampleOf(world.Entities, world.Walker, 1.0).Serial, after);
}

TEST(TransformHistoryRelocation, TheCaptureAfterThatBlendsInTheNewSpaceAlone)
{
    WalkWorld world;
    world.WalkAndCross();
    world.Capture();
    world.Step(kMapping.Rotation.RotateVector(Vec3d(1.0f, 0.0f, 0.0f)));
    world.Capture();

    EXPECT_EQ(world.Entities.TryGet<WorldTransformHistory>(world.Walker)->State, HistoryState::Steady);
    EXPECT_TRUE(Near(world.PresentedAt(0.0), kMapping.TransformPoint(Vec3d(2.0f, 0.0f, 0.0f))));
}

TEST(TransformHistoryRelocation, AChildIsDrawnThroughItsRelocatedParent)
{
    WalkWorld world;
    const EntityId child = world.Entities.CreateEntity();
    const Transform3f above{ Vec3d(0.0f, 2.0f, 0.0f), Quatf::Identity(), Vec3d::One() };
    world.Entities.AddComponent<LocalTransform>(child, LocalTransform{ above });
    world.Entities.AddComponent<WorldTransform>(child, WorldTransform{ above });
    world.Entities.AddComponent<Parent>(child, Parent{ world.Walker });
    world.WalkAndCross();
    world.Capture();

    EXPECT_TRUE(Near(PresentationPoseOf(world.Entities, child, 0.125).Position, Vec3d(1.125f, 2.0f, 0.0f)));
    EXPECT_TRUE(
        Near(PresentationPoseOf(world.Entities, child, 0.5).Position, kMapping.TransformPoint(Vec3d(1.5f, 2.0f, 0.0f))));
}

TEST(TransformHistoryRelocation, ASnapOutranksACarryWhicheverCameFirst)
{
    for (const bool snapFirst : { true, false })
    {
        WalkWorld world;
        world.Capture();
        if (snapFirst)
            RequestTransformHistorySnap(world.Entities, world.Walker);
        (void)RelocateEntity(world.Entities, world.Walker, RigidRelocation{ .Mapping = kMapping });
        if (!snapFirst)
            RequestTransformHistorySnap(world.Entities, world.Walker);
        world.Capture();

        const WorldTransformHistory& history = *world.Entities.TryGet<WorldTransformHistory>(world.Walker);
        EXPECT_EQ(history.State, HistoryState::Steady);
        EXPECT_TRUE(Near(world.PresentedAt(0.0), kMapping.TransformPoint(Vec3d::Zero()))) << snapFirst;
    }
}

TEST(TransformHistoryRelocation, TwoCrossingsInOneTickComposeAndCrossAtTheLater)
{
    WalkWorld world;
    world.Capture();
    world.Step(Vec3d(1.0f, 0.0f, 0.0f));
    world.Capture();
    const Transform3f back = InverseRigidMapping(kMapping);
    (void)RelocateEntity(world.Entities, world.Walker, RigidRelocation{ .Mapping = kMapping, .TickFraction = 0.2f });
    (void)RelocateEntity(world.Entities, world.Walker, RigidRelocation{ .Mapping = back, .TickFraction = 0.6f });
    world.Step(Vec3d(1.0f, 0.0f, 0.0f));
    world.Capture();

    EXPECT_TRUE(Near(world.PresentedAt(0.5), Vec3d(1.5f, 0.0f, 0.0f)))
        << "there and back again composes to no move at all";
    EXPECT_FLOAT_EQ(world.Entities.TryGet<WorldTransformHistory>(world.Walker)->CrossedAt, 0.6f);
}

// The pose drawn before the later fraction is the one from before both.
TEST(TransformHistoryRelocation, TheUpKeptIsTheOneBeforeTheFirstCrossingOfTheTick)
{
    const auto from = [](const Vec3d& up) { return PoseCarry{ .RootUpBefore = up }; };
    WorldTransformHistory history;
    history.State = HistoryState::Steady;
    CarryWorldTransformHistory(history, from(Vec3d::Right()), 0.2f);
    CarryWorldTransformHistory(history, from(Vec3d::Forward()), 0.6f);
    EXPECT_EQ(history.CrossingRootUpBefore, Vec3d::Right());

    history.State = HistoryState::Crossing;
    CarryWorldTransformHistory(history, from(Vec3d::Forward()), 0.2f);
    EXPECT_EQ(history.CrossingRootUpBefore, Vec3d::Forward());
}

namespace
{
    // A tick of falling ten metres a second through a floor and out of a wall, standing up
    // half a metre higher and a little out; the centre passes the plane at kCrossedAt.
    struct FallThroughAFloor : WalkWorld
    {
        const Transform3f Mapping{ Vec3d(50.0f, 4.0f, 0.0f),
                                   Quatf::FromAxisAngle(Vec3d::Right(), std::numbers::pi_v<float> * 0.5f), Vec3d::One() };
        const Vec3d Start{ 0.3f, 0.25f, 0.2f };
        const Vec3d Fall{ 0.0f, -1.0f, 0.0f };
        const Vec3d StoodUp{ 0.0f, 0.5f, 0.1f };
        const float Yaw = 2.0f;
        EntityId Held;

        FallThroughAFloor()
        {
            Step(Start);
            Held = Spawn(Start + Vec3d(0.4f, 0.0f, 0.0f));
            Entities.AddComponent<Parent>(Held, Parent{ Walker });
            Entities.TryGet<LocalTransform>(Held)->Value.Position = Vec3d(0.4f, 0.0f, 0.0f);
            Capture();
            Step(Fall);
            Entities.TryGet<WorldTransform>(Held)->Value.Position += Fall;
            Transform3f upright = PoseMappingAbout(Mapping, Start + Fall, Yaw, Vec3d::Up());
            upright.Position += StoodUp;
            EXPECT_EQ(RelocateEntity(Entities, Walker, RigidRelocation{ .Mapping = Mapping,
                                                                        .PoseMapping = upright,
                                                                        .TickFraction = kCrossedAt }).Outcome,
                      RelocationOutcome::Relocated);
            Capture();
        }

        Transform3f Drawn(EntityId entity, double alpha) const { return PresentationPoseOf(Entities, entity, alpha); }
    };
}

TEST(TransformHistoryRelocation, StandingUpShowsNothingBeforeThePlane)
{
    const FallThroughAFloor world;
    for (const double alpha : { 0.0, 0.1, 0.2, 0.2499 })
    {
        const Vec3d falling = world.Start + world.Fall * static_cast<float>(alpha);
        EXPECT_TRUE(Near(world.Drawn(world.Walker, alpha).Position, falling)) << alpha;
        EXPECT_TRUE(world.Drawn(world.Walker, alpha).Rotation.NearlyEquals(Quatf::Identity(), 1e-5f)) << alpha;
        EXPECT_TRUE(Near(world.Drawn(world.Held, alpha).Position, falling + Vec3d(0.4f, 0.0f, 0.0f))) << alpha;
    }
}

TEST(TransformHistoryRelocation, TheCentreComesOutOfThePlaneWhereItWentInAndMovesUpFromThere)
{
    const FallThroughAFloor world;
    const auto through = [&](double alpha) {
        return world.Mapping.TransformPoint(world.Start + world.Fall * static_cast<float>(alpha));
    };
    EXPECT_TRUE(Near(world.Drawn(world.Walker, kCrossedAt).Position, through(kCrossedAt)));
    EXPECT_TRUE(Near(world.Drawn(world.Walker, 0.625).Position, through(0.625) + world.StoodUp * 0.5f));
    EXPECT_TRUE(Near(world.Drawn(world.Walker, 1.0).Position, through(1.0) + world.StoodUp));

    const Quatf upright = Quatf::FromAxisAngle(Vec3d::Up(), world.Yaw);
    for (const double alpha : { 0.25, 0.6, 1.0 })
        EXPECT_TRUE(world.Drawn(world.Walker, alpha).Rotation.NearlyEquals(upright, 1e-5f))
            << "upright and turned at once, " << alpha;
    EXPECT_TRUE(Near(world.Drawn(world.Held, 1.0).Position,
                     through(1.0) + world.StoodUp + upright.RotateVector(Vec3d(0.4f, 0.0f, 0.0f))));
}

TEST(TransformHistoryRelocation, ATiltedCrossingAndAnUprightOneInOneTickCompose)
{
    WalkWorld world;
    world.Capture();
    const Vec3d step(1.0f, 0.0f, 0.0f);
    world.Step(step);
    const Transform3f tilted{ Vec3d(0.0f, 9.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Backward(), 1.0f), Vec3d::One() };
    const Vec3d stoodUp(0.0f, 0.3f, 0.0f);
    Transform3f upright = PoseMappingAbout(tilted, step, 0.5f, Vec3d::Up());
    upright.Position += stoodUp;
    (void)RelocateEntity(world.Entities, world.Walker,
                         RigidRelocation{ .Mapping = tilted, .PoseMapping = upright, .TickFraction = 0.2f });
    (void)RelocateEntity(world.Entities, world.Walker,
                         RigidRelocation{ .Mapping = kMapping, .PoseMapping = kMapping, .TickFraction = 0.6f });
    world.Capture();

    EXPECT_TRUE(Near(world.PresentedAt(0.5), step * 0.5f)) << "drawn from before both until the later";
    EXPECT_TRUE(Near(world.PresentedAt(1.0), kMapping.TransformPoint(tilted.TransformPoint(step) + stoodUp)));
    EXPECT_TRUE(PresentationPoseOf(world.Entities, world.Walker, 1.0)
                    .Rotation.NearlyEquals(kMapping.Rotation * Quatf::FromAxisAngle(Vec3d::Up(), 0.5f), 1e-5f));
}
