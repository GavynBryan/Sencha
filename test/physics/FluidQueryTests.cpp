// Which fluid holds a point, how deep, and where its surface is.

#include <gtest/gtest.h>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <world/transform/TransformComponents.h>

#include <numbers>

namespace
{
struct Pools
{
    PhysicsWorld Physics;
    World Entities;
    RigidBodyBinding Bodies{ Physics };

    Pools()
    {
        Entities.RegisterComponent<LocalTransform>();
        RegisterPhysicsComponents(Entities);
    }

    EntityId AddSensor(const CollisionShape& shape, const Transform3f& place)
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(entity, LocalTransform{ place });
        Entities.AddComponent<Collider>(entity, Collider{ .Shape = shape, .IsTrigger = true });
        return entity;
    }

    EntityId AddPool(const CollisionShape& shape, const Transform3f& place)
    {
        const EntityId pool = AddSensor(shape, place);
        Entities.AddComponent<FluidVolume>(pool, FluidVolume{});
        return pool;
    }

    void Bind()
    {
        StoragePartitionSet partitions;
        partitions.Add(StoragePartitionId::Default());
        Bodies.SyncToPhysics(Entities, partitions, 1.0f / 60.0f);
    }

    [[nodiscard]] std::optional<FluidSample> At(const Vec3d& point) const
    {
        return QueryFluidAt(Entities, PhysicsQueries(Physics), point);
    }
};

Transform3f At(const Vec3d& position)
{
    return Transform3f{ position, Quatf::Identity(), Vec3d::One() };
}
} // namespace

TEST(FluidQuery, APointInAPoolHasItsDepthUnderTheTopOfTheBox)
{
    Pools pools;
    const EntityId pool = pools.AddPool(CollisionShape::MakeBox(Vec3d(5.0f, 2.0f, 5.0f)), At(Vec3d(0.0f, 10.0f, 0.0f)));
    pools.Bind();

    const std::optional<FluidSample> sample = pools.At(Vec3d(1.0f, 9.0f, 0.0f));
    ASSERT_TRUE(sample.has_value());
    EXPECT_EQ(sample->Volume, pool);
    EXPECT_NEAR(sample->Depth, 3.0f, 1.0e-5f);
    EXPECT_EQ(sample->Surface.Normal, Vec3d::Up());
    EXPECT_NEAR(sample->Surface.SignedDistanceTo(Vec3d(0.0f, 12.0f, 0.0f)), 0.0f, 1.0e-5f);

    EXPECT_FALSE(pools.At(Vec3d(1.0f, 12.1f, 0.0f)).has_value()) << "above the surface";
    EXPECT_FALSE(pools.At(Vec3d(5.1f, 11.0f, 0.0f)).has_value()) << "beside the pool";
}

TEST(FluidQuery, ASensorThatIsNoFluidHoldsNone)
{
    Pools pools;
    const EntityId trigger = pools.AddSensor(CollisionShape::MakeBox(Vec3d::One()), At(Vec3d::Zero()));
    pools.Bind();
    EXPECT_FALSE(pools.At(Vec3d::Zero()).has_value());
    EXPECT_FALSE(FluidSurfaceOf(pools.Entities, trigger).has_value());
}

TEST(FluidQuery, AVolumeThatIsNoSensorHasNoSurface)
{
    Pools pools;
    const EntityId solid = pools.AddPool(CollisionShape::MakeBox(Vec3d::One()), At(Vec3d::Zero()));
    pools.Entities.TryGet<Collider>(solid)->IsTrigger = false;
    EXPECT_FALSE(FluidSurfaceOf(pools.Entities, solid).has_value());
}

// Two boxes that make one pool with a deep end: what is under the shallow one's floor is
// still measured from the surface they share.
TEST(FluidQuery, WhereVolumesOverlapTheHighestSurfaceCounts)
{
    Pools pools;
    (void)pools.AddPool(CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f)), At(Vec3d(0.0f, 0.0f, 0.0f)));
    const EntityId high = pools.AddPool(CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f)), At(Vec3d(2.0f, 1.0f, 0.0f)));
    pools.Bind();

    const std::optional<FluidSample> shared = pools.At(Vec3d(1.0f, 0.0f, 0.0f));
    ASSERT_TRUE(shared.has_value());
    EXPECT_EQ(shared->Volume, high);
    EXPECT_NEAR(shared->Depth, 3.0f, 1.0e-5f);
}

TEST(FluidQuery, TheSurfaceFollowsTheEntitysScaleAndStaysLevelWhenItIsTurned)
{
    Pools pools;
    CollisionShape raised = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    raised.Center = Vec3d(0.0f, 1.0f, 0.0f);
    const EntityId scaled = pools.AddPool(
        raised, Transform3f{ Vec3d(0.0f, 5.0f, 0.0f), Quatf::Identity(), Vec3d(1.0f, 3.0f, 1.0f) });
    const EntityId turned = pools.AddPool(
        CollisionShape::MakeBox(Vec3d::One()),
        Transform3f{ Vec3d::Zero(), Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float> / 4.0f),
                     Vec3d::One() });

    EXPECT_NEAR(FluidSurfaceOf(pools.Entities, scaled)->SignedDistanceTo(Vec3d(0.0f, 11.0f, 0.0f)), 0.0f, 1.0e-5f);
    EXPECT_NEAR(FluidSurfaceOf(pools.Entities, turned)->SignedDistanceTo(Vec3d(0.0f, std::numbers::sqrt2_v<float>, 0.0f)),
                0.0f, 1.0e-5f);
}

TEST(FluidQuery, ASurfaceIsFoundFromWithinReachOfItAndNoFurther)
{
    Pools pools;
    (void)pools.AddPool(CollisionShape::MakeBox(Vec3d(5.0f, 0.1f, 5.0f)), At(Vec3d(0.0f, -0.1f, 0.0f)));
    pools.Bind();
    const PhysicsQueries queries(pools.Physics);
    const std::optional<Plane> near = FluidSurfaceNear(pools.Entities, queries, Vec3d(0.0f, 0.9f, 0.0f), 1.0f);
    ASSERT_TRUE(near.has_value()) << "however shallow the fluid is";
    EXPECT_NEAR(near->SignedDistanceTo(Vec3d(0.0f, 0.9f, 0.0f)), 0.9f, 1.0e-5f);
    EXPECT_FALSE(FluidSurfaceNear(pools.Entities, queries, Vec3d(0.0f, 1.1f, 0.0f), 1.0f).has_value());
    EXPECT_FALSE(FluidSurfaceNear(pools.Entities, queries, Vec3d(5.3f, 0.1f, 0.0f), 1.0f).has_value())
        << "a point beside the fluid is not over it";
}

TEST(FluidQuery, ASurfaceOutOfReachIsNotFoundFromInsideItsFluid)
{
    Pools pools;
    (void)pools.AddPool(CollisionShape::MakeBox(Vec3d(5.0f, 5.0f, 5.0f)), At(Vec3d(0.0f, -5.0f, 0.0f)));
    pools.Bind();
    const PhysicsQueries queries(pools.Physics);
    EXPECT_FALSE(FluidSurfaceNear(pools.Entities, queries, Vec3d(0.0f, -3.0f, 0.0f), 1.0f).has_value());
    EXPECT_TRUE(FluidSurfaceNear(pools.Entities, queries, Vec3d(0.0f, -0.9f, 0.0f), 1.0f).has_value());
}

TEST(FluidQuery, AVolumeThatLeavesPhysicsHoldsNothing)
{
    Pools pools;
    (void)pools.AddPool(CollisionShape::MakeBox(Vec3d::One()), At(Vec3d::Zero()));
    pools.Bind();
    ASSERT_TRUE(pools.At(Vec3d::Zero()).has_value());
    pools.Bodies.SyncToPhysics(pools.Entities, StoragePartitionSet{}, 1.0f / 60.0f);
    EXPECT_FALSE(pools.At(Vec3d::Zero()).has_value());
}

TEST(CollisionShapeReach, IsHowFarEachShapeGoesAlongADirection)
{
    const Vec3d diagonal = Vec3d(1.0f, 1.0f, 0.0f).Normalized();
    EXPECT_NEAR(CollisionShapeReach(CollisionShape::MakeBox(Vec3d(1.0f, 2.0f, 3.0f)), Vec3d::Up()), 2.0f, 1.0e-6f);
    EXPECT_NEAR(CollisionShapeReach(CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f)), diagonal),
                std::numbers::sqrt2_v<float>, 1.0e-6f);
    EXPECT_NEAR(CollisionShapeReach(CollisionShape::MakeSphere(0.5f), diagonal), 0.5f, 1.0e-6f);
    EXPECT_NEAR(CollisionShapeReach(CollisionShape::MakeCapsule(0.5f, 1.0f), Vec3d::Up()), 1.5f, 1.0e-6f);
    EXPECT_NEAR(CollisionShapeReach(CollisionShape::MakeCapsule(0.5f, 1.0f), Vec3d(1.0f, 0.0f, 0.0f)), 0.5f, 1.0e-6f);

    CollisionShape lying = CollisionShape::MakeBox(Vec3d(1.0f, 2.0f, 3.0f));
    lying.Orientation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float> / 2.0f);
    lying.Center = Vec3d(0.0f, 5.0f, 0.0f);
    EXPECT_NEAR(CollisionShapeReach(lying, Vec3d::Up()), 6.0f, 1.0e-5f);
    EXPECT_NEAR(CollisionShapeReach(lying, Vec3d::Down()), -4.0f, 1.0e-5f) << "all of it is above the origin";
}
