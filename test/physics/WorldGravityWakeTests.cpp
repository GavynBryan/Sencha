// The physics world is told the World's gravity before each step, and a different
// one wakes what sleeps (docs/physics/rigid-bodies.md, "The world's gravity").

#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <utility>

namespace
{
// A floor and a crate the level authored asleep on it.
struct SleepingRoom
{
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    StoragePartitionSet Partitions;
    World Entities;
    PhysicsStepSystem Step;
    EntityId Crate;

    SleepingRoom()
    {
        Partitions.Add(StoragePartitionId::Default());
        Entities.RegisterComponent<LocalTransform>();
        RegisterPhysicsComponents(Entities);
        (void)Box(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(10.0f, 0.5f, 10.0f));
        Crate = Box(Vec3d(0.0f, 0.5f, 0.0f), Vec3d(0.5f, 0.5f, 0.5f));
        Entities.AddComponent<RigidBody>(Crate, RigidBody{ .Motion = BodyMotion::Dynamic, .Asleep = true });
    }

    EntityId Box(const Vec3d& centre, const Vec3d& half)
    {
        const EntityId entity = Entities.CreateEntity();
        Transform3f pose = Transform3f::Identity();
        pose.Position = centre;
        Entities.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        Entities.AddComponent<Collider>(entity, Collider{ CollisionShape::MakeBox(half) });
        return entity;
    }

    void Tick()
    {
        PhysicsContext context{ .Config = Config, .Runtime = Loop, .Time = FixedSimTime{}, .Entities = Entities,
                                .Partitions = Partitions, .Logic = nullptr };
        Step.Physics(context);
    }

    bool Awake()
    {
        return Step.GetSimulation().IsBodyActive(std::as_const(Entities).TryGet<PhysicsBodyLink>(Crate)->Body);
    }
};
} // namespace

TEST(WorldGravityWake, AnotherStrengthWakesASleepingBody)
{
    SleepingRoom room;
    room.Tick();
    ASSERT_FALSE(room.Awake());

    room.Entities.SetResource(WorldGravity{ .Strength = 3.0f });
    room.Tick();
    EXPECT_TRUE(room.Awake());
    EXPECT_FALSE(std::as_const(room.Entities).TryGet<RigidBody>(room.Crate)->Asleep);
}

TEST(WorldGravityWake, TheSameStrengthWakesNothing)
{
    SleepingRoom room;
    for (int tick = 0; tick < 5; ++tick)
    {
        room.Tick();
        EXPECT_FALSE(room.Awake()) << tick;
    }
    room.Entities.SetResource(WorldGravity{});
    room.Tick();
    EXPECT_FALSE(room.Awake()) << "the default, said aloud";
}

TEST(WorldGravityWake, AWorldWithItsOwnStrengthLeavesWhatItsLevelAuthoredAsleep)
{
    SleepingRoom room;
    room.Entities.SetResource(WorldGravity{ .Strength = 3.0f });
    for (int tick = 0; tick < 5; ++tick)
    {
        room.Tick();
        EXPECT_FALSE(room.Awake()) << tick;
    }
}

TEST(WorldGravityWake, ThePhysicsWorldWakesOnlyOnADifferentAcceleration)
{
    PhysicsWorld world;
    BodyDesc desc;
    desc.Shape = CollisionShape::MakeSphere(0.5f);
    desc.Motion = BodyMotion::Dynamic;
    desc.StartAsleep = true;
    const PhysicsBodyId ball = world.AddBody(desc);

    world.SetGravity(Gravity{}.Acceleration());
    EXPECT_FALSE(world.IsBodyActive(ball));

    world.SetGravity(Vec3d(2.0f, 0.0f, 0.0f));
    EXPECT_TRUE(world.IsBodyActive(ball));
    world.Step(0.5f);
    EXPECT_NEAR(world.GetLinearVelocity(ball).X, 1.0f, 0.05f) << "and it falls that way";
}
