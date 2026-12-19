// VelocityRisingAtLeast: the least speed along up a body leaves with, worked out from a rise.
// RiseClearsRim: whether a rise brings a character's feet to the rim of an opening in a floor.

#include <math/Angle.h>
#include <math/MinimumRise.h>
#include <math/Quat.h>

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

namespace
{
    constexpr float kGravity = 9.81f;
}

TEST(MinimumRise, OnlySpeedAlongUpIsRaisedAndOnlyWhenItIsTooLittle)
{
    const float forOneMetre = std::sqrt(2.0f * kGravity);
    const float forOneMetrePulledHarder = std::sqrt(2.0f * kGravity * 2.07f);
    struct Case
    {
        const char* Name;
        Vec3d Velocity;
        float Acceleration;
        float Rise;
        Vec3d Expected;
    };
    const std::vector<Case> cases{
        { "at rest", { 0, 0, 0 }, kGravity, 1.0f, { 0, forOneMetre, 0 } },
        { "rising slowly", { 1.5f, 2.0f, -0.5f }, kGravity, 1.0f, { 1.5f, forOneMetre, -0.5f } },
        { "sinking", { 1.5f, -3.0f, 0 }, kGravity, 1.0f, { 1.5f, forOneMetre, 0 } },
        { "pulled harder", { 1.5f, 2.0f, 0 }, kGravity * 2.07f, 1.0f, { 1.5f, forOneMetrePulledHarder, 0 } },
        { "just fast enough", { 0.1f, forOneMetre, 0.3f }, kGravity, 1.0f, { 0.1f, forOneMetre, 0.3f } },
        { "far faster", { 0.1f, 40.7f, 0.3f }, kGravity, 1.0f, { 0.1f, 40.7f, 0.3f } },
        { "no rise", { 0.1f, 0.2f, 0.3f }, kGravity, 0.0f, { 0.1f, 0.2f, 0.3f } },
        { "an infinite rise", { 0.1f, 0.2f, 0.3f }, kGravity, std::numeric_limits<float>::infinity(),
          { 0.1f, 0.2f, 0.3f } },
        { "nothing pulling", { 0.1f, 0.2f, 0.3f }, 0.0f, 1.0f, { 0.1f, 0.2f, 0.3f } },
        { "pulled up", { 0.1f, 0.2f, 0.3f }, -kGravity, 1.0f, { 0.1f, 0.2f, 0.3f } },
    };
    for (const Case& c : cases)
    {
        const Vec3d raised = VelocityRisingAtLeast(c.Velocity, Vec3d::Up(), c.Acceleration, c.Rise);
        EXPECT_EQ(raised.X, c.Expected.X) << c.Name;
        EXPECT_NEAR(raised.Y, c.Expected.Y, 1e-5f) << c.Name;
        EXPECT_EQ(raised.Z, c.Expected.Z) << c.Name;
        const bool alreadyEnough = c.Velocity == c.Expected;
        EXPECT_EQ(raised == c.Velocity, alreadyEnough) << c.Name << ": bit for bit";
    }
}

TEST(MinimumRise, UpIsWhicheverWayItIsGiven)
{
    const Vec3d up = Vec3d(1.0f, 2.0f, -2.0f) * (1.0f / 3.0f);
    const Vec3d velocity(3.0f, -1.0f, 0.5f);
    const Vec3d raised = VelocityRisingAtLeast(velocity, up, kGravity, 0.7f);
    EXPECT_NEAR(raised.Dot(up), std::sqrt(2.0f * kGravity * 0.7f), 1e-5f);
    const Vec3d across = velocity - up * velocity.Dot(up);
    EXPECT_LT((raised - up * raised.Dot(up) - across).Magnitude(), 1e-5f);
}

TEST(MinimumRise, TheRimIsClearedFromHalfTheCharactersHeightAndTheAllowance)
{
    constexpr float kHeight = 1.8f;
    const auto facing = [](const Quatf& rotation) {
        Transform3f transform = Transform3f::Identity();
        transform.Rotation = rotation;
        return MakeApertureFrame(transform, Vec2d{ 1.0f, 2.0f });
    };
    const ApertureFrame inAFloor = facing(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f)));
    const ApertureFrame inACeiling = facing(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f)));
    const ApertureFrame inAWall = facing(Quatf::Identity());

    const float enough = RiseToReachRim(kHeight);
    EXPECT_NEAR(enough, kHeight * 0.5f + kRimRiseAllowance, 1e-6f);
    EXPECT_TRUE(RiseClearsRim(inAFloor, enough, kHeight));
    EXPECT_FALSE(RiseClearsRim(inAFloor, std::nextafter(enough, 0.0f), kHeight));
    EXPECT_FALSE(RiseClearsRim(inAFloor, kHeight * 0.5f, kHeight)) << "half the height alone leaves a tick's gravity short";
    for (const ApertureFrame& withNoRim : { inACeiling, inAWall })
        EXPECT_TRUE(RiseClearsRim(withNoRim, 0.0f, kHeight));
}
