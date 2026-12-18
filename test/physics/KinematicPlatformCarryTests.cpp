// A character standing on a kinematic body that game code moves through its
// transform, run through the real fixed tick: movement composes the ground's
// velocity into the request, the body step moves the platform, and the mover
// sweeps the character with it (docs/physics/rigid-bodies.md, "Kinematic bodies").

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr double kDt = 1.0 / 60.0;
constexpr float kCapsuleCentre = 0.95f;
// Long enough after the platform starts for ground friction to match its speed.
constexpr int kSettleTicks = 60;
constexpr int kRideTicks = 300;

struct PlatformRide
{
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    DataAssetCache DataAssets;
    EngineSchedule Schedule;
    World Entities;
    StoragePartitionSet Partitions;
    std::uint64_t TickIndex = 0;

    PlatformRide()
    {
        ComponentStorageTraits<LocalTransform>::Register(Entities);
        RegisterPhysicsComponents(Entities);
        RegisterMovement(Entities);
        RegisterPhysics(Schedule);
        RegisterAbilityKitSystems(Schedule);
        RegisterMovementSystems(Schedule, DataAssets);
        Schedule.Init();
        Partitions.Add(StoragePartitionId::Default());
    }

    ~PlatformRide() { Schedule.Shutdown(); }

    EntityId Platform(const Transform3f& pose)
    {
        const EntityId platform = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(platform, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(platform, WorldTransform{ pose });
        Entities.AddComponent<Collider>(platform, Collider{ CollisionShape::MakeBox(Vec3d(4.0f, 0.25f, 4.0f)) });
        Entities.AddComponent<RigidBody>(platform, RigidBody{ .Motion = BodyMotion::Kinematic });
        return platform;
    }

    EntityId Character(const Vec3d& feet)
    {
        const EntityId character = Entities.CreateEntity();
        const Transform3f pose{ feet + Vec3d(0.0f, kCapsuleCentre, 0.0f), Quatf::Identity(), Vec3d::One() };
        Entities.AddComponent<LocalTransform>(character, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(character, WorldTransform{ pose });
        Entities.AddComponent<CharacterController>(character, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        return character;
    }

    // As game logic moves a platform: a new transform each tick, before physics.
    void Tick(EntityId platform, const Transform3f& pose)
    {
        Entities.TryGet<LocalTransform>(platform)->Value = pose;
        const FixedSimTime time{ .DeltaSeconds = kDt, .TickIndex = TickIndex++ };
        FixedLogicContext logic{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                 .Partitions = Partitions };
        Schedule.RunFixedLogic(logic);
        PhysicsContext physics{ Config, Runtime, time, Entities, Partitions, &Partitions };
        Schedule.RunPhysics(physics);
        PropagateTransforms(Entities, Partitions, TransformPropagationDomain::Simulation);
    }

    Vec3d Feet(EntityId character) const
    {
        return Entities.TryGet<LocalTransform>(character)->Value.Position - Vec3d(0.0f, kCapsuleCentre, 0.0f);
    }

    const SupportState& Support(EntityId character) const { return *Entities.TryGet<SupportState>(character); }
};

Transform3f At(const Vec3d& position, const Quatf& rotation = Quatf::Identity())
{
    return Transform3f{ position, rotation, Vec3d::One() };
}

float YawAbout(const Vec3d& point)
{
    return std::atan2(-point.Z, point.X);
}
} // namespace

TEST(KinematicPlatformCarry, ACharacterIsCarriedAtThePlatformsSpeed)
{
    PlatformRide ride;
    const Vec3d start(0.0f, -0.25f, 0.0f);
    const EntityId platform = ride.Platform(At(start));
    const EntityId rider = ride.Character(Vec3d(1.0f, 0.0f, 0.5f));
    for (int tick = 0; tick < 30; ++tick)
        ride.Tick(platform, At(start));
    ASSERT_EQ(ride.Support(rider).Kind, SupportKind::Stable);

    const Vec3d speed(2.0f, 0.0f, 0.0f);
    int moving = 0;
    const auto advance = [&] {
        ++moving;
        ride.Tick(platform, At(start + speed * static_cast<float>(moving * kDt)));
    };
    for (int tick = 0; tick < kSettleTicks; ++tick)
        advance();

    const Vec3d offset = ride.Feet(rider) - ride.Entities.TryGet<LocalTransform>(platform)->Value.Position;
    for (int tick = 0; tick < kRideTicks; ++tick)
    {
        const Vec3d before = ride.Feet(rider);
        advance();
        const Vec3d carried = (ride.Feet(rider) - before) * static_cast<float>(1.0 / kDt);
        ASSERT_NEAR(carried.X, speed.X, 1e-3f) << "tick " << tick;
        ASSERT_NEAR(carried.Z, 0.0f, 1e-3f) << "tick " << tick;
        ASSERT_EQ(ride.Support(rider).Kind, SupportKind::Stable) << "tick " << tick;
        ASSERT_EQ(ride.Support(rider).Surface, platform) << "tick " << tick;
        ASSERT_NEAR(ride.Support(rider).SurfaceVelocity.X, speed.X, 1e-3f) << "tick " << tick;
    }
    const Vec3d drift = ride.Feet(rider) - ride.Entities.TryGet<LocalTransform>(platform)->Value.Position - offset;
    EXPECT_LT(drift.Magnitude(), 1e-4f) << "five seconds on the platform end where they began on it";
}

// Ground carry is the contact point's velocity, which carries a rider round a turntable.
TEST(KinematicPlatformCarry, ACharacterIsCarriedRoundATurntable)
{
    PlatformRide ride;
    const Vec3d centre(0.0f, -0.25f, 0.0f);
    const EntityId table = ride.Platform(At(centre));
    const float radius = 2.0f;
    const EntityId rider = ride.Character(Vec3d(radius, 0.0f, 0.0f));
    for (int tick = 0; tick < 30; ++tick)
        ride.Tick(table, At(centre));
    ASSERT_EQ(ride.Support(rider).Kind, SupportKind::Stable);

    const float spin = 1.0f;
    int turning = 0;
    const auto advance = [&] {
        ++turning;
        const float angle = spin * static_cast<float>(turning * kDt);
        ride.Tick(table, At(centre, Quatf::FromAxisAngle(Vec3d::Up(), angle)));
    };
    for (int tick = 0; tick < kSettleTicks; ++tick)
        advance();

    const float yawBefore = YawAbout(ride.Feet(rider));
    const float radiusBefore = Vec3d(ride.Feet(rider).X, 0.0f, ride.Feet(rider).Z).Magnitude();
    const int ticks = 120;
    for (int tick = 0; tick < ticks; ++tick)
    {
        advance();
        ASSERT_EQ(ride.Support(rider).Surface, table) << "tick " << tick;
    }
    const Vec3d feet = ride.Feet(rider);
    EXPECT_NEAR(YawAbout(feet) - yawBefore, spin * static_cast<float>(ticks * kDt), 1e-3f)
        << "two seconds round at the table's rate";
    EXPECT_NEAR(Vec3d(feet.X, 0.0f, feet.Z).Magnitude(), radiusBefore, 1e-3f)
        << "it stays as far from the axis as it started";
}

namespace
{
// The highest a rider gets above a lift that rises at `speed` for a second and then goes on at `after`.
float HopAtTheTop(float speed, float after = 0.0f)
{
    PlatformRide ride;
    const Vec3d start(0.0f, -0.25f, 0.0f);
    const EntityId lift = ride.Platform(At(start));
    const EntityId rider = ride.Character(Vec3d::Zero());
    for (int tick = 0; tick < 30; ++tick)
        ride.Tick(lift, At(start));
    float highest = 0.0f;
    for (int tick = 1; tick <= 150; ++tick)
    {
        const int later = std::clamp(tick - 60, 0, 30);
        const Vec3d at =
            start + Vec3d::Up() * ((speed * static_cast<float>(std::min(tick, 60)) + after * static_cast<float>(later))
                                   * static_cast<float>(kDt));
        ride.Tick(lift, At(at));
        if (tick >= 30)
            highest = std::max(highest, ride.Feet(rider).Y - at.Y - 0.25f);
    }
    EXPECT_EQ(ride.Support(rider).Surface, lift);
    return highest;
}
} // namespace

TEST(KinematicPlatformCarry, ALiftThatStopsLeavesItsRiderStanding)
{
    for (const float speed : { 0.5f, 1.2f, 2.0f })
    {
        EXPECT_LT(HopAtTheTop(speed), 0.03f) << speed;
        EXPECT_LT(HopAtTheTop(speed, -speed), 0.03f) << speed << " and down again";
    }
}

TEST(KinematicPlatformCarry, OneThatStopsFromGreatSpeedThrowsItsRider)
{
    EXPECT_GT(HopAtTheTop(6.0f), 1.0f);
}
