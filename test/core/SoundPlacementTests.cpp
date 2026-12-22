// Which side a sound is heard on, and how loud, follow where the listener stands and faces.

#include "../../engine/src/audio/SoundPlacement.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace
{
constexpr DistanceFalloff kFar{ .Inner = 1.0f, .Outer = 10000.0f };

float PanAt(const Transform3f& listener, const Vec3d& position)
{
    return PlaceSound(listener, position, kFar).Pan;
}
} // namespace

TEST(SoundPlacement, SidesFollowTheListener)
{
    Transform3f listener = Transform3f::Identity();
    listener.Position = Vec3d(100.0f, 2.0f, -50.0f);
    const Vec3d eastOf = listener.Position + Vec3d(10.0f, 0.0f, 0.0f);
    EXPECT_GT(PanAt(listener, eastOf), 0.7f);
    EXPECT_LT(PanAt(listener, listener.Position - Vec3d(10.0f, 0.0f, 0.0f)), -0.7f);

    listener.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
    EXPECT_LT(PanAt(listener, eastOf), -0.7f) << "turned round, it is on the other side";
}

TEST(SoundPlacement, AheadBehindAndOverheadAreInTheMiddle)
{
    for (const Vec3d& offset : { Vec3d(0, 0, -5), Vec3d(0, 0, 5), Vec3d(0, 5, 0), Vec3d(0, 0, 0) })
        EXPECT_NEAR(PanAt(Transform3f::Identity(), offset), 0.0f, 1e-6f);
}

TEST(SoundPlacement, NoSoundLeavesAnEarSilent)
{
    EXPECT_LT(PanAt(Transform3f::Identity(), Vec3d(5000, 0, 0)), 0.9f);
}

TEST(SoundPlacement, WalkingThroughASoundDoesNotJumpSides)
{
    const Transform3f listener = Transform3f::Identity();
    float previous = PanAt(listener, Vec3d(-2.0f, 0, 0));
    for (float x = -2.0f; x <= 2.0f; x += 0.05f)
    {
        const float pan = PanAt(listener, Vec3d(x, 0, 0));
        EXPECT_LT(std::abs(pan - previous), 0.06f) << x;
        previous = pan;
    }
}

TEST(SoundPlacement, LoudnessFallsFromFullToNothing)
{
    const auto gainAt = [](float metres) {
        return PlaceSound(Transform3f::Identity(), Vec3d(0, 0, -metres), { .Inner = 2.0f, .Outer = 10.0f }).Gain;
    };
    EXPECT_FLOAT_EQ(gainAt(0.0f), 1.0f);
    EXPECT_FLOAT_EQ(gainAt(2.0f), 1.0f);
    EXPECT_FLOAT_EQ(gainAt(6.0f), 0.25f) << "half way, a quarter";
    EXPECT_FLOAT_EQ(gainAt(10.0f), 0.0f);
    EXPECT_FLOAT_EQ(gainAt(500.0f), 0.0f);
}
