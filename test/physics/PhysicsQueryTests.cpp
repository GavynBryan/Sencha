// Read-only spatial queries (raycast / sweep / overlap / sensors) over a PhysicsWorld.
// Bodies carry a packed EntityId in user data; queries report that entity.

#include <gtest/gtest.h>

#include <cmath>
#include <optional>
#include <vector>

#include <physics/PhysicsQueries.h>
#include <physics/RigidBodyBinding.h> // PackEntity
#include <physics/PhysicsWorld.h>

namespace
{
const EntityId kBoxEntity{ 7, 1 };

PhysicsBodyId AddBoxAtOrigin(PhysicsWorld& world)
{
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f)); // top face at y = 1
    box.Position = Vec3d::Zero();
    box.Motion = BodyMotion::Static;
    box.Layer = CollisionLayer::Static;
    box.UserData = PackEntity(kBoxEntity);
    return world.AddBody(box);
}
} // namespace

TEST(PhysicsQueries, RaycastHitsBoxAndReportsEntity)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    const RaycastHit hit = queries.Raycast(Vec3d(0.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 10.0f);

    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.Entity, kBoxEntity);
    EXPECT_NEAR(hit.Distance, 4.0f, 0.05f); // y 5 -> box top y 1
    EXPECT_NEAR(hit.Point.Y, 1.0f, 0.05f);
    EXPECT_NEAR(hit.Normal.Y, 1.0f, 0.05f);
}

TEST(PhysicsQueries, RaycastMissesWhenOffTarget)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    const RaycastHit hit = queries.Raycast(Vec3d(10.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 10.0f);

    EXPECT_FALSE(hit.Hit);
}

TEST(PhysicsQueries, OverlapShapeFindsBox)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    std::vector<EntityId> hits;
    queries.OverlapShape(CollisionShape::MakeSphere(2.0f), Vec3d::Zero(), Quatf::Identity(), hits);

    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0], kBoxEntity);
}

TEST(PhysicsQueries, OverlapShapeEmptyWhenDisjoint)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    std::vector<EntityId> hits;
    queries.OverlapShape(CollisionShape::MakeSphere(0.5f), Vec3d(20.0f, 0.0f, 0.0f), Quatf::Identity(), hits);

    EXPECT_TRUE(hits.empty());
}

TEST(PhysicsQueries, SweepSphereHitsBoxTop)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    const ShapeSweepHit hit = queries.SweepShape(
        CollisionShape::MakeSphere(0.5f),
        Vec3d(0.0f, 5.0f, 0.0f),
        Quatf::Identity(),
        Vec3d(0.0f, -1.0f, 0.0f),
        10.0f);

    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.Entity, kBoxEntity);
    // Sphere (r 0.5) center stops at box top (y 1) + radius = y 1.5, i.e. 3.5 of 10.
    EXPECT_NEAR(hit.Fraction, 0.35f, 0.03f);
    EXPECT_NEAR(hit.Normal.Y, 1.0f, 0.05f);
}

namespace
{
const EntityId kTriggerEntity{ 9, 1 };

// A thin sensor slab at y = 3, between the ray origin at y = 5 and the box.
PhysicsBodyId AddTriggerAbove(PhysicsWorld& world)
{
    BodyDesc trigger;
    trigger.Shape = CollisionShape::MakeBox(Vec3d(2.0f, 0.1f, 2.0f));
    trigger.Position = Vec3d(0.0f, 3.0f, 0.0f);
    trigger.Motion = BodyMotion::Static;
    trigger.Layer = CollisionLayer::Trigger;
    trigger.IsTrigger = true;
    trigger.UserData = PackEntity(kTriggerEntity);
    return world.AddBody(trigger);
}

const Vec3d kDown(0.0f, -1.0f, 0.0f);
const Vec3d kAbove(0.0f, 5.0f, 0.0f);
} // namespace

TEST(PhysicsQueries, UnfilteredRaycastStopsOnTrigger)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    AddTriggerAbove(world);
    PhysicsQueries queries(world);

    const RaycastHit hit = queries.Raycast(kAbove, kDown, 10.0f);

    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.Entity, kTriggerEntity);
}

TEST(PhysicsQueries, FilteredRaycastSkipsTriggersByDefault)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    AddTriggerAbove(world);
    PhysicsQueries queries(world);

    const RaycastHit hit = queries.Raycast(kAbove, kDown, 10.0f, PhysicsQueryFilter{});

    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.Entity, kBoxEntity);
    EXPECT_NEAR(hit.Distance, 4.0f, 0.05f);
}

TEST(PhysicsQueries, FilteredRaycastCanIncludeTriggers)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    AddTriggerAbove(world);
    PhysicsQueries queries(world);

    const RaycastHit hit = queries.Raycast(kAbove, kDown, 10.0f, PhysicsQueryFilter{ .IncludeTriggers = true });

    ASSERT_TRUE(hit.Hit);
    EXPECT_EQ(hit.Entity, kTriggerEntity);
}

TEST(PhysicsQueries, FilteredRaycastPassesThroughIgnoredEntities)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);
    const EntityId ignored[] = { kBoxEntity };

    const RaycastHit hit = queries.Raycast(kAbove, kDown, 10.0f, PhysicsQueryFilter{ .IgnoreEntities = ignored });

    EXPECT_FALSE(hit.Hit);
}

TEST(PhysicsQueries, RaycastBodyMeetsThatBodyAlone)
{
    PhysicsWorld world;
    const PhysicsBodyId box = AddBoxAtOrigin(world);
    AddTriggerAbove(world);
    PhysicsQueries queries(world);

    const std::optional<float> metres = queries.RaycastBody(box, kAbove, kDown, 10.0f);
    ASSERT_TRUE(metres.has_value()) << "the trigger above it is not in the way";
    EXPECT_NEAR(*metres, 4.0f, 0.05f);
    EXPECT_FALSE(queries.RaycastBody(box, kAbove, kDown, 3.0f).has_value());
    EXPECT_FALSE(queries.RaycastBody(box, Vec3d(5.0f, 5.0f, 0.0f), kDown, 10.0f).has_value());

    world.SetBodyTransform(box, Vec3d(5.0f, 1.0f, 0.0f), Quatf::Identity());
    EXPECT_NEAR(queries.RaycastBody(box, Vec3d(5.0f, 5.0f, 0.0f), kDown, 10.0f).value_or(0.0f), 3.0f, 0.05f);
    world.RemoveBody(box);
    EXPECT_FALSE(queries.RaycastBody(box, Vec3d(5.0f, 5.0f, 0.0f), kDown, 10.0f).has_value());
}

TEST(PhysicsQueries, RaycastBodyMeetsATrigger)
{
    PhysicsWorld world;
    const PhysicsBodyId trigger = AddTriggerAbove(world);
    EXPECT_TRUE(PhysicsQueries(world).RaycastBody(trigger, kAbove, kDown, 10.0f).has_value());
}

// A trace from inside a body does not report the body it starts in when told to
// pass through it, and does without the filter.
TEST(PhysicsQueries, AnIgnoredEntityIsNotHit)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    PhysicsQueries queries(world);

    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(5.0f, 0.5f, 5.0f));
    floor.Position = Vec3d(0.0f, -5.0f, 0.0f);
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    const EntityId floorEntity{ 10, 1 };
    floor.UserData = PackEntity(floorEntity);
    (void)world.AddBody(floor);

    const EntityId ignored[] = { kBoxEntity };
    EXPECT_EQ(queries.Raycast(kAbove, kDown, 20.0f).Entity, kBoxEntity);
    const RaycastHit passed = queries.Raycast(kAbove, kDown, 20.0f, PhysicsQueryFilter{ .IgnoreEntities = ignored });
    ASSERT_TRUE(passed.Hit);
    EXPECT_EQ(passed.Entity, floorEntity);

    std::vector<EntityId> hits;
    queries.OverlapShape(CollisionShape::MakeSphere(2.0f), Vec3d::Zero(), Quatf::Identity(), hits,
                         PhysicsQueryFilter{ .IgnoreEntities = ignored });
    EXPECT_TRUE(hits.empty());

    const ShapeSweepHit swept = queries.SweepShape(CollisionShape::MakeSphere(0.25f), kAbove, Quatf::Identity(), kDown,
                                                   20.0f, PhysicsQueryFilter{ .IgnoreEntities = ignored });
    ASSERT_TRUE(swept.Hit);
    EXPECT_EQ(swept.Entity, floorEntity);
}

TEST(PhysicsQueries, SensorsAtNamesTheSensorsThatHoldAPointAndNoSolidBody)
{
    PhysicsWorld world;
    AddBoxAtOrigin(world);
    BodyDesc sensor;
    sensor.Shape = CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f));
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    for (const std::uint32_t index : { 9u, 8u })
    {
        sensor.UserData = PackEntity(EntityId{ index, 1 });
        (void)world.AddBody(sensor);
    }

    std::vector<EntityId> held{ kBoxEntity };
    PhysicsQueries(world).SensorsAt(Vec3d::Zero(), held);
    EXPECT_EQ(held, (std::vector<EntityId>{ EntityId{ 8, 1 }, EntityId{ 9, 1 } }));
    PhysicsQueries(world).SensorsAt(Vec3d(0.0f, 3.0f, 0.0f), held);
    EXPECT_TRUE(held.empty());
}
