// A body made without saying whose it is belongs to no entity, whoever reads it, and two
// bodies may be made from one cached shape.

#include "ContactScene.h"

#include <gtest/gtest.h>

#include <physics/CharacterMover.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/SensorOverlaps.h>

#include <array>

namespace
{
using namespace ContactScene;

const Vec3d kDown(0.0f, -1.0f, 0.0f);

BodyDesc WithoutEntity(BodyDesc desc)
{
    desc.UserData = BodyDesc{}.UserData;
    return desc;
}
} // namespace

TEST(EntitylessBody, NoUserDataNamesNoEntity)
{
    EXPECT_FALSE(UnpackEntity(BodyDesc{}.UserData).IsValid());
    EXPECT_FALSE(UnpackEntity(PackEntity(EntityId{})).IsValid());
    const EntityId first{ 0, 1 };
    EXPECT_EQ(UnpackEntity(PackEntity(first)), first) << "the first entity a world makes has index 0";
}

TEST(EntitylessBody, QueriesFindItAndNameNothing)
{
    PhysicsWorld world;
    (void)world.AddBody(WithoutEntity(Ground()));
    const PhysicsQueries queries(world);

    const RaycastHit ray = queries.Raycast(Vec3d(0.0f, 5.0f, 0.0f), kDown, 10.0f);
    EXPECT_TRUE(ray.Hit);
    EXPECT_FALSE(ray.Entity.IsValid());

    const ShapeSweepHit sweep = queries.SweepShape(CollisionShape::MakeSphere(0.5f), Vec3d(0.0f, 5.0f, 0.0f),
                                                   Quatf::Identity(), kDown, 10.0f);
    EXPECT_TRUE(sweep.Hit);
    EXPECT_FALSE(sweep.Entity.IsValid());

    std::vector<EntityId> touched;
    queries.OverlapShape(CollisionShape::MakeSphere(0.5f), Vec3d::Zero(), Quatf::Identity(), touched);
    EXPECT_EQ(touched, std::vector<EntityId>{ EntityId{} }) << "something is there, and it is no entity";

    SourcedTriangles triangles;
    world.CollectStaticTriangles(Aabb3d(Vec3d(-1.0f, -1.0f, -1.0f), Vec3d(1.0f, 1.0f, 1.0f)), Vec3d::Zero(), triangles);
    ASSERT_FALSE(triangles.Sources.empty());
    EXPECT_FALSE(triangles.Sources.front().Entity.IsValid());
}

// Callers pass their instigator whether or not they have one.
TEST(EntitylessBody, IgnoringNoEntityIgnoresNothing)
{
    PhysicsWorld world;
    CollisionShapeCache shapes;
    world.SetShapeCache(&shapes);
    (void)world.AddBody(WithoutEntity(Ground()));
    const std::array<EntityId, 1> ignored{ EntityId{} };
    const PhysicsQueryFilter filter{ .IgnoreEntities = ignored };
    const PhysicsQueries queries(world);
    const auto expectFound = [&] {
        EXPECT_TRUE(queries.Raycast(Vec3d(0.0f, 5.0f, 0.0f), kDown, 10.0f, filter).Hit);
        std::vector<EntityId> touched;
        queries.OverlapShape(CollisionShape::MakeSphere(0.5f), Vec3d::Zero(), Quatf::Identity(), touched, filter);
        EXPECT_FALSE(touched.empty());
    };
    expectFound();

    // A triangle whose source is no entity, which is asked about triangle by triangle.
    PhysicsWorld sourced;
    sourced.SetShapeCache(&shapes);
    const std::array<Vec3d, 3> triangle{ Vec3d(-20.0f, 0.0f, -20.0f), Vec3d(0.0f, 0.0f, 20.0f),
                                         Vec3d(20.0f, 0.0f, -20.0f) };
    const std::array<TriangleSource, 1> sources{ TriangleSource{} };
    BodyDesc mesh = WithoutEntity(Ground());
    mesh.Position = Vec3d::Zero();
    mesh.MeshShape = shapes.BuildMesh(triangle).Shape;
    mesh.TriangleSources = sources;
    ASSERT_TRUE(sourced.AddBody(mesh).IsValid());
    EXPECT_TRUE(PhysicsQueries(sourced).Raycast(Vec3d(0.0f, 5.0f, 0.0f), kDown, 10.0f, filter).Hit);
}

TEST(EntitylessBody, ItsContactsAreNamedByItsBodyAlone)
{
    PhysicsWorld world;
    const PhysicsBodyId floor = world.AddBody(WithoutEntity(Ground()));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    world.Step(kDt);

    ASSERT_EQ(world.ContactEvents().size(), 1u);
    const BodyContact& contact = world.ContactEvents()[0].Contact;
    EXPECT_EQ(contact.FirstEntity, kMover);
    EXPECT_EQ(contact.FirstBody, crate);
    EXPECT_FALSE(contact.SecondEntity.IsValid());
    EXPECT_EQ(contact.SecondBody, floor);
}

TEST(EntitylessBody, SensorsNeitherSeeItNorReportThroughIt)
{
    const auto observed = [](bool sensorHasEntity, bool crateHasEntity) {
        PhysicsWorld world;
        BodyDesc sensor;
        sensor.IsTrigger = true;
        sensor.Layer = CollisionLayer::Trigger;
        if (sensorHasEntity)
            sensor.UserData = PackEntity(kGround);
        (void)world.AddBody(sensor);
        const BodyDesc crate = Crate(Vec3d::Zero());
        (void)world.AddBody(crateHasEntity ? crate : WithoutEntity(crate));
        SensorOverlaps overlaps;
        overlaps.Begin();
        world.ObserveSensors(overlaps);
        EXPECT_TRUE(overlaps.Commit(1));
        return overlaps.Occurrences().size();
    };

    EXPECT_EQ(observed(true, true), 1u);
    EXPECT_EQ(observed(true, false), 0u);
    EXPECT_EQ(observed(false, true), 0u);
}

TEST(EntitylessBody, ACharacterStandsOnItAndOnNoEntity)
{
    PhysicsWorld world;
    (void)world.AddBody(WithoutEntity(Ground()));
    CharacterMoverConfig config;
    CharacterMover mover(world, config, Vec3d(0.0f, config.Height * 0.5f + 0.05f, 0.0f));
    CharacterMoveRequest request(Gravity{}.Acceleration(), Vec3d::Up());
    request.Velocity = Vec3d(0.0f, -1.0f, 0.0f);
    request.DeltaSeconds = kDt;
    CharacterMoveResult moved;
    for (int tick = 0; tick < 30; ++tick)
        moved = mover.Move(request);

    EXPECT_EQ(moved.Support.Kind, CharacterSupportKind::Stable);
    EXPECT_FALSE(moved.Support.Surface.IsValid());
}

TEST(SharedCollisionShape, OutlivesEitherBodyAndTheHandle)
{
    PhysicsWorld world;
    CollisionShapeCache shapes;
    world.SetShapeCache(&shapes);
    const std::array<Vec3d, 6> square{ Vec3d(-2.0f, 0.0f, -2.0f), Vec3d(-2.0f, 0.0f, 2.0f), Vec3d(2.0f, 0.0f, 2.0f),
                                       Vec3d(-2.0f, 0.0f, -2.0f), Vec3d(2.0f, 0.0f, 2.0f), Vec3d(2.0f, 0.0f, -2.0f) };
    const CollisionShapeHandle shape = shapes.BuildMesh(square).Shape;
    ASSERT_TRUE(shape.IsValid());

    BodyDesc desc = Ground();
    desc.MeshShape = shape;
    desc.Position = Vec3d::Zero();
    const PhysicsBodyId owned = world.AddBody(desc);
    desc.Position = Vec3d(10.0f, 3.0f, 0.0f);
    const PhysicsBodyId proxy = world.AddBody(WithoutEntity(desc));
    ASSERT_TRUE(owned.IsValid());
    ASSERT_TRUE(proxy.IsValid());
    const PhysicsBodyId onOwned = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    const PhysicsBodyId onProxy = world.AddBody(Crate(Vec3d(10.0f, 3.5f, 0.0f)));
    const auto step = [&](int ticks) { (void)StepEvents(world, ticks); };
    const auto height = [&](PhysicsBodyId body) { return world.GetBodyTransform(body).Position.Y; };
    step(30);
    EXPECT_NEAR(height(onOwned), 0.5f, 0.02f);
    EXPECT_NEAR(height(onProxy), 3.5f, 0.02f);

    world.RemoveBody(owned);
    shapes.Release(shape);
    step(60);
    EXPECT_LT(height(onOwned), -1.0f);
    EXPECT_NEAR(height(onProxy), 3.5f, 0.02f);

    world.RemoveBody(proxy);
    step(60);
    EXPECT_LT(height(onProxy), 2.5f);
}
