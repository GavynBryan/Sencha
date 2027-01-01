// A character standing on a kinematic body that game code moves through its
// transform, run through the real fixed tick: movement composes the ground's
// velocity into the request, the body step moves the platform, and the mover
// sweeps the character with it (docs/physics/rigid-bodies.md, "Kinematic bodies").

#include "PlatformRide.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace
{
constexpr double kDt = kRideTickSeconds;
// Long enough after the platform starts for ground friction to match its speed.
constexpr int kSettleTicks = 60;
constexpr int kRideTicks = 300;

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
