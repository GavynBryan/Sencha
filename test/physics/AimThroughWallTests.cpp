// A character walked or backed into a wall whose other end lies in a floor or a ceiling
// (docs/gameplay/relocation.md, "Aim"): its aim, its body and its held stick agree.

#include "LinkedOpenings.h"

#include <gtest/gtest.h>

#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <string>

using namespace LinkCrossingTest;

namespace
{
    struct Gait
    {
        const char* Name;
        // The look's heading when it goes straight at the hall's wall, in degrees.
        float Heading;
        Vec3d Held;
    };
    const Gait kGaits[] = { { "walking in", -90.0f, Vec3d::Forward() }, { "backing in", 90.0f, Vec3d::Backward() } };

    float YawBetween(float a, float b) { return std::remainder(a - b, 2.0f * std::numbers::pi_v<float>); }

    const LookOrientation& LookAt(LinkedOpenings& fx, EntityId walker)
    {
        return *fx.Reader().TryGet<LookOrientation>(walker);
    }

    EntityId WalkerLooking(LinkedOpenings& fx, const Vec3d& centre, const AimAngles& aim)
    {
        const EntityId walker = fx.Walker(centre);
        World& world = fx.Runtime.Entities();
        LookOrientation& look = *world.TryGet<LookOrientation>(walker);
        ApplyLook(look, aim.Yaw, aim.Pitch);
        world.TryGet<LocalTransform>(walker)->Value.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw);
        return walker;
    }

    // Walks until the tick it crosses in and checks what that tick left; the change of heading.
    float CrossAndCheck(LinkedOpenings& fx, EntityId walker, const Walk& walk, const AimAngles& aim)
    {
        for (int tick = 0; tick < 120 && fx.Crossings(walker) == 0; ++tick)
            fx.Step(walker, walk);
        EXPECT_EQ(fx.Crossings(walker), 1u);
        const LookOrientation look = LookAt(fx, walker);
        const float change = YawBetween(look.Yaw, aim.Yaw);
        EXPECT_NEAR(look.Pitch, aim.Pitch, 1e-5f);

        const Quatf body = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation;
        EXPECT_NEAR(YawBetween(YawAboutWorldUp(body), look.Yaw), 0.0f, 1e-4f) << "the body faces along the aim";
        const Vec3d wished = fx.Reader().TryGet<MovementIntent>(walker)->WishDir;
        const Vec3d asked = fx.HoldStick(walker, walk).WishDir;
        EXPECT_LT((wished - asked).Magnitude(), 1e-4f) << "the key goes on asking for the way it asked";
        return change;
    }
}

TEST(AimThroughWall, OutOfAFloorEveryAimTurnsAlikeAndAHeldKeyWalksOffTheRim)
{
    std::optional<float> headingChange;
    for (const Gait& gait : kGaits)
        for (const float side : { -30.0f, -15.0f, 0.0f, 15.0f, 30.0f })
            for (float pitch = -60.0f; pitch <= 60.0f; pitch += 10.0f)
            {
                SCOPED_TRACE(std::format("{} {} degrees to a side, looking {}", gait.Name, side, pitch));
                const AimAngles aim{ ToRadians(gait.Heading + side), ToRadians(pitch) };
                const Walk walk{ .Held = gait.Held };
                WallToFloor fx;
                const float away = 0.7f;
                const EntityId walker =
                    WalkerLooking(fx, Vec3d{ 40.0f - away, kStanding + 0.02f, away * std::tan(ToRadians(side)) }, aim);

                const float change = CrossAndCheck(fx, walker, walk, aim);
                if (!headingChange)
                    headingChange = change;
                EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f);

                const Vec3d wished = fx.HoldStick(walker, walk).WishDir;
                Vec3d before = fx.Centre(walker);
                for (int tick = 0; tick < 200 && !fx.Stands(walker); ++tick)
                {
                    fx.Step(walker, walk);
                    ASSERT_EQ(fx.HoldStick(walker, walk).WishDir, wished) << "tick " << tick;
                    const Vec3d centre = fx.Centre(walker);
                    ASSERT_GT((centre - before).Dot(wished), -1e-3f) << "tick " << tick << ": went back on itself";
                    before = centre;
                }
                EXPECT_EQ(fx.Crossings(walker), 1u) << "fell back in";
                EXPECT_TRUE(fx.Stands(walker));
                EXPECT_TRUE(std::abs(before.X) > kHalfWidth || std::abs(before.Z) > kHalfHeight);
            }
}

TEST(AimThroughWall, OutOfACeilingEveryAimTurnsAlike)
{
    std::optional<float> headingChange;
    for (const Gait& gait : kGaits)
        for (const float side : { -30.0f, -15.0f, 0.0f, 15.0f, 30.0f })
            for (float pitch = -60.0f; pitch <= 60.0f; pitch += 10.0f)
            {
                SCOPED_TRACE(std::format("{} {} degrees to a side, looking {}", gait.Name, side, pitch));
                const AimAngles aim{ ToRadians(gait.Heading + side), ToRadians(pitch) };
                LinkedOpenings fx(kOutOfACeiling, kOutOfAWall, kHalfHeight, kDefaultRise);
                const EntityId walker = WalkerLooking(
                    fx, Vec3d{ 39.3f, kStanding + 0.02f, 0.7f * std::tan(ToRadians(side)) }, aim);
                const float change = CrossAndCheck(fx, walker, { .Held = gait.Held }, aim);
                if (!headingChange)
                    headingChange = change;
                EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f);
            }
}

// A body with no look is read as one looking level along it, so a wall turns it as it turns everyone.
TEST(AimThroughWall, ABodyWithNoLookTurnsAsOneWithALook)
{
    std::optional<float> headingChange;
    for (const float side : { -30.0f, 0.0f, 30.0f, 90.0f, 180.0f })
    {
        SCOPED_TRACE(side);
        const float yaw = ToRadians(-90.0f + side);
        WallToFloor fx;
        const EntityId walker = WalkerLooking(fx, Vec3d{ 39.3f, kStanding + 0.02f, 0.0f }, { yaw, 0.0f });
        fx.Runtime.Entities().RemoveComponent<LookOrientation>(walker);
        fx.Runtime.Entities().TryGet<KinematicState>(walker)->Velocity = Vec3d{ 6.0f, 0.0f, 0.0f };
        for (int tick = 0; tick < 60 && fx.Crossings(walker) == 0; ++tick)
            fx.Step(walker, { .Stick = 0.0f });
        ASSERT_EQ(fx.Crossings(walker), 1u);
        const float change =
            YawBetween(YawAboutWorldUp(fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation), yaw);
        if (!headingChange)
            headingChange = change;
        EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f);
    }
}
