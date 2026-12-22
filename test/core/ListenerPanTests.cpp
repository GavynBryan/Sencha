// Which side a sound is heard on follows where the listener stands and faces.

#include "../../engine/src/audio/ListenerPan.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

TEST(ListenerPan, SidesFollowTheListener)
{
    Transform3f listener = Transform3f::Identity();
    listener.Position = Vec3d(100.0f, 2.0f, -50.0f);
    const Vec3d eastOf = listener.Position + Vec3d(10.0f, 0.0f, 0.0f);
    EXPECT_GT(ListenerPan(listener, eastOf), 0.7f);
    EXPECT_LT(ListenerPan(listener, listener.Position - Vec3d(10.0f, 0.0f, 0.0f)), -0.7f);

    listener.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
    EXPECT_LT(ListenerPan(listener, eastOf), -0.7f) << "turned round, it is on the other side";
}

TEST(ListenerPan, AheadBehindAndOverheadAreInTheMiddle)
{
    const Transform3f listener = Transform3f::Identity();
    for (const Vec3d& offset : { Vec3d(0, 0, -5), Vec3d(0, 0, 5), Vec3d(0, 5, 0), Vec3d(0, 0, 0) })
        EXPECT_NEAR(ListenerPan(listener, offset), 0.0f, 1e-6f);
}

TEST(ListenerPan, NoSoundLeavesAnEarSilent)
{
    const Transform3f listener = Transform3f::Identity();
    EXPECT_LT(ListenerPan(listener, Vec3d(5000, 0, 0)), 0.9f);
}

TEST(ListenerPan, WalkingThroughASoundDoesNotJumpSides)
{
    const Transform3f listener = Transform3f::Identity();
    float previous = ListenerPan(listener, Vec3d(-2.0f, 0, 0));
    for (float x = -2.0f; x <= 2.0f; x += 0.05f)
    {
        const float pan = ListenerPan(listener, Vec3d(x, 0, 0));
        EXPECT_LT(std::abs(pan - previous), 0.06f) << x;
        previous = pan;
    }
}
