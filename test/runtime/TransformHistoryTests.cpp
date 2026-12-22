#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/SimulationAuthority.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

namespace
{
    struct HistoryWorld
    {
        World Entities;
        StoragePartitionSet Partitions;

        HistoryWorld()
        {
            Entities.RegisterComponent<LocalTransform>();
            Entities.RegisterComponent<WorldTransform>();
            Entities.RegisterComponent<WorldTransformHistory>();
            Entities.RegisterComponent<RelocationSerial>();
            Partitions.Add(StoragePartitionId::Default());
        }

        EntityId SpawnAt(float x)
        {
            const EntityId entity = Entities.CreateEntity();
            Transform3f pose;
            pose.Position = Vec3d(x, 0.0f, 0.0f);
            Entities.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            Entities.AddComponent<WorldTransformHistory>(entity, WorldTransformHistory{});
            return entity;
        }

        void MoveTo(EntityId entity, float x)
        {
            Transform3f pose;
            pose.Position = Vec3d(x, 0.0f, 0.0f);
            Entities.TryGet<WorldTransform>(entity)->Value = pose;
        }

        const WorldTransformHistory& HistoryOf(EntityId entity)
        {
            return *Entities.TryGet<WorldTransformHistory>(entity);
        }

        void Capture(bool snapAll = false)
        {
            CaptureWorldTransformHistory(Entities, Partitions, snapAll);
        }
    };
}

TEST(TransformHistory, FirstCaptureHasNothingToBlendFrom)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(5.0f);

    world.Capture();

    // A spawn must render where it was placed, not blend in from the origin.
    const WorldTransformHistory& history = world.HistoryOf(entity);
    EXPECT_FLOAT_EQ(history.Previous.Position.X, 5.0f);
    EXPECT_FLOAT_EQ(history.Current.Position.X, 5.0f);
    EXPECT_EQ(history.State, HistoryState::Steady);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, 0.0).Position.X, 5.0f);
}

// A zone still drawn after it stops simulating would show it swinging between the two poses.
TEST(TransformHistory, WhatIsNoLongerCapturedRestsWhereItWasLast)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();
    world.MoveTo(entity, 1.0f);
    world.Capture();
    ASSERT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(entity), 0.25).Position.X, 0.25f);

    SettleWorldTransformHistory(world.Entities, world.Partitions);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(entity), 0.25).Position.X, 1.0f);

    world.MoveTo(entity, 2.0f);
    world.Capture();
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(entity), 0.5).Position.X, 1.5f);
}

// A teleport asks the one it moves; what hangs from it, at any depth, went too.
TEST(TransformHistory, WhatIsParentedUnderASnapSnapsWithIt)
{
    HistoryWorld world;
    world.Entities.RegisterComponent<Parent>();
    const EntityId root = world.SpawnAt(0.0f);
    const EntityId bare = world.Entities.CreateEntity();
    const EntityId child = world.SpawnAt(1.0f);
    const EntityId other = world.SpawnAt(2.0f);
    world.Entities.AddComponent<Parent>(bare, Parent{ root });
    world.Entities.AddComponent<Parent>(child, Parent{ bare });
    world.Capture();

    for (const EntityId entity : { root, child, other })
        world.MoveTo(entity, 100.0f);
    RequestTransformHistorySnap(world.Entities, root);
    EXPECT_TRUE(SnapsAtNextCapture(world.Entities, child));
    EXPECT_FALSE(SnapsAtNextCapture(world.Entities, other));
    world.Capture();
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(child), 0.5).Position.X, 100.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(other), 0.5).Position.X, 51.0f);

    world.MoveTo(child, 101.0f);
    world.Capture();
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(child), 0.5).Position.X, 100.5f) << "once";
}

TEST(TransformHistory, CaptureShiftsCurrentIntoPrevious)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();

    world.MoveTo(entity, 1.0f);
    world.Capture();

    const WorldTransformHistory& history = world.HistoryOf(entity);
    EXPECT_FLOAT_EQ(history.Previous.Position.X, 0.0f);
    EXPECT_FLOAT_EQ(history.Current.Position.X, 1.0f);
}

TEST(TransformHistory, ResolveBlendsBetweenTheLastTwoTicks)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();
    world.MoveTo(entity, 10.0f);
    world.Capture();

    const WorldTransformHistory& history = world.HistoryOf(entity);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, 0.0).Position.X, 0.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, 0.5).Position.X, 5.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, 1.0).Position.X, 10.0f);
}

TEST(TransformHistory, ResolveClampsAlphaOutsideTheTick)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();
    world.MoveTo(entity, 10.0f);
    world.Capture();

    const WorldTransformHistory& history = world.HistoryOf(entity);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, -1.0).Position.X, 0.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(history, 2.0).Position.X, 10.0f);
}

TEST(TransformHistory, ThePositionAloneResolvesAsThePoseOnEitherSideOfACrossing)
{
    WorldTransformHistory history;
    history.Previous.Position = Vec3d(0.0f, 0.0f, 0.0f);
    history.Current.Position = Vec3d(10.0f, 0.0f, 0.0f);
    history.Current.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 1.0f);
    history.State = HistoryState::Steady;
    const Transform3f mapping(Vec3d(100.0f, 0.0f, 5.0f), Quatf::FromAxisAngle(Vec3d::Up(), 1.5f), Vec3d::One());
    const auto expectSame = [&](double alpha) {
        const Vec3d pose = ResolvePresentationPose(history, alpha).Position;
        const Vec3d position = ResolvePresentationPosition(history, alpha);
        EXPECT_NEAR(position.X, pose.X, 1.0e-4f) << "alpha " << alpha;
        EXPECT_NEAR(position.Y, pose.Y, 1.0e-4f) << "alpha " << alpha;
        EXPECT_NEAR(position.Z, pose.Z, 1.0e-4f) << "alpha " << alpha;
    };
    for (const double alpha : { 0.0, 0.3, 1.0 })
        expectSame(alpha);
    CarryWorldTransformHistory(history,
                               PoseCarry{ .Mapping = mapping, .Turn = mapping.Rotation, .Shift = Vec3d(0.0f, 0.4f, 0.1f) },
                               0.5f);
    ASSERT_EQ(history.State, HistoryState::Carrying);
    for (const double alpha : { 0.0, 0.3, 1.0 })
        expectSame(alpha);
    history.State = HistoryState::Crossing;
    for (const double alpha : { 0.25, 0.75 })
        expectSame(alpha);
}

TEST(TransformHistory, SnapAllCollapsesEveryHistory)
{
    HistoryWorld world;
    const EntityId first = world.SpawnAt(0.0f);
    const EntityId second = world.SpawnAt(100.0f);
    world.Capture();

    world.MoveTo(first, 1.0f);
    world.MoveTo(second, 200.0f);
    world.Capture(/*snapAll*/ true);

    // A frame-wide discontinuity has no previous pose worth blending from, so
    // nothing streaks across the gap.
    EXPECT_FLOAT_EQ(world.HistoryOf(first).Previous.Position.X, 1.0f);
    EXPECT_FLOAT_EQ(world.HistoryOf(second).Previous.Position.X, 200.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(second), 0.0).Position.X, 200.0f);
}

TEST(TransformHistory, RequestSnapAffectsOnlyThatEntity)
{
    HistoryWorld world;
    const EntityId teleported = world.SpawnAt(0.0f);
    const EntityId walking = world.SpawnAt(0.0f);
    world.Capture();

    RequestTransformHistorySnap(world.Entities, teleported);
    world.MoveTo(teleported, 500.0f);
    world.MoveTo(walking, 1.0f);
    world.Capture();

    // The teleported entity appears at its destination; its neighbour still
    // blends normally.
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(teleported), 0.0).Position.X, 500.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(walking), 0.0).Position.X, 0.0f);
    EXPECT_FLOAT_EQ(ResolvePresentationPose(world.HistoryOf(walking), 1.0).Position.X, 1.0f);
}

TEST(TransformHistory, SnapRequestOnEntityWithoutHistoryIsHarmless)
{
    HistoryWorld world;
    const EntityId bare = world.Entities.CreateEntity();

    RequestTransformHistorySnap(world.Entities, bare);

    EXPECT_FALSE(world.Entities.HasComponent<WorldTransformHistory>(bare));
}

// A presentation consumer keeps the serial of the pose it last drew; it moves
// exactly when the drawn pose stops being continuous, whatever the ticks per frame.
TEST(TransformHistory, ATeleportIsObservableAcrossAnyNumberOfTicksAndSkippedFrames)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();
    const auto drawn = [&] { return PresentationSampleOf(world.Entities, entity, 1.0).Serial; };
    const std::uint32_t seen = drawn();

    world.MoveTo(entity, 1.0f);
    world.Capture();
    world.MoveTo(entity, 2.0f);
    world.Capture();
    EXPECT_EQ(drawn(), seen) << "fast motion is not a discontinuity";

    RequestTransformHistorySnap(world.Entities, entity);
    world.MoveTo(entity, 500.0f);
    EXPECT_NE(RelocationSerialOf(world.Entities, entity), seen) << "the serial moves at the request";
    EXPECT_EQ(drawn(), seen) << "a frame with no tick still draws the old blend, so nothing is discontinuous yet";
    EXPECT_FLOAT_EQ(PresentationSampleOf(world.Entities, entity, 1.0).Pose.Position.X, 2.0f);

    world.Capture();
    world.MoveTo(entity, 501.0f);
    world.Capture();
    world.MoveTo(entity, 502.0f);
    world.Capture();
    EXPECT_NE(drawn(), seen) << "a consumer that looks after three ticks, or after skipping frames, still sees it";
    const std::uint32_t after = drawn();
    EXPECT_EQ(after, RelocationSerialOf(world.Entities, entity));
    world.MoveTo(entity, 503.0f);
    world.Capture();
    EXPECT_EQ(drawn(), after);
}

TEST(TransformHistory, AnUnmappedSnapAdvancesTheSerialOncePerCaptureAndRecordsNoMapping)
{
    HistoryWorld world;
    const EntityId entity = world.SpawnAt(0.0f);
    EXPECT_TRUE(world.Entities.HasComponent<RelocationSerial>(entity)) << "the history brings its serial";
    RequestTransformHistorySnap(world.Entities, entity);
    world.Capture();
    EXPECT_EQ(RelocationSerialOf(world.Entities, entity), 0u) << "a spawn has nothing drawn before it to jump from";
    world.Capture(/*snapAll*/ true);
    EXPECT_EQ(RelocationSerialOf(world.Entities, entity), 0u) << "a frame-wide discontinuity moves no entity";

    RequestTransformHistorySnap(world.Entities, entity);
    RequestTransformHistorySnap(world.Entities, entity);
    EXPECT_EQ(RelocationSerialOf(world.Entities, entity), 1u) << "two requests before one capture are one jump";
    world.Capture();
    RequestTransformHistorySnap(world.Entities, entity);
    EXPECT_EQ(RelocationSerialOf(world.Entities, entity), 2u);
    const FrameRelocations* record = world.Entities.TryGetResource<FrameRelocations>();
    EXPECT_TRUE(record == nullptr || record->All().empty()) << "a snap has no mapping to record";
}

TEST(TransformHistory, AClientsSnapLeavesTheAuthoritysSerialAlone)
{
    HistoryWorld world;
    world.Entities.SetResource(SimulationAuthority{ .Authoritative = false });
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();

    RequestTransformHistorySnap(world.Entities, entity);
    EXPECT_EQ(world.HistoryOf(entity).State, HistoryState::Snapping) << "the client still draws its own correction";
    EXPECT_EQ(RelocationSerialOf(world.Entities, entity), 0u);
}

TEST(TransformHistory, AClientsCorrectionSeenBeforeItsCaptureKeepsTheSerialItIsDrawnAfter)
{
    HistoryWorld world;
    world.Entities.SetResource(SimulationAuthority{ .Authoritative = false });
    const EntityId entity = world.SpawnAt(0.0f);
    world.Capture();
    const auto drawn = [&] { return PresentationSampleOf(world.Entities, entity, 1.0).Serial; };
    const std::uint32_t seen = drawn();

    RequestTransformHistorySnap(world.Entities, entity);
    world.MoveTo(entity, 40.0f);
    EXPECT_EQ(drawn(), seen) << "a frame with no tick draws the old pose after the serial it always had";
    world.Capture();
    EXPECT_EQ(drawn(), seen) << "the correction moved no serial, so no consumer sees a jump at all";
}

TEST(TransformHistory, ASampleCarriesTheSerialOfTheEntityWhoseHistoryDecidesThePose)
{
    HistoryWorld world;
    world.Entities.RegisterComponent<Parent>();
    const EntityId root = world.SpawnAt(10.0f);
    const EntityId child = world.Entities.CreateEntity();
    Transform3f offset;
    offset.Position = Vec3d(0.0f, 1.0f, 0.0f);
    world.Entities.AddComponent<LocalTransform>(child, LocalTransform{ offset });
    world.Entities.AddComponent<Parent>(child, Parent{ root });
    const EntityId bare = world.Entities.CreateEntity();
    world.Entities.AddComponent<LocalTransform>(bare, LocalTransform{ offset });
    world.Capture();

    RequestTransformHistorySnap(world.Entities, root);
    world.MoveTo(root, 90.0f);
    world.Capture();

    const PresentationSample sample = PresentationSampleOf(world.Entities, child, 0.5);
    EXPECT_EQ(sample.Serial, RelocationSerialOf(world.Entities, root))
        << "a child drawn from its parent's history jumps when the parent does";
    EXPECT_NE(sample.Serial, 0u);
    EXPECT_FLOAT_EQ(sample.Pose.Position.X, 90.0f);
    EXPECT_FLOAT_EQ(sample.Pose.Position.Y, 1.0f);
    EXPECT_EQ(PresentationSampleOf(world.Entities, bare, 0.5).Serial, 0u) << "never relocated";
    EXPECT_EQ(PresentationSampleOf(world.Entities, EntityId{}, 0.5).Serial, 0u);
}
