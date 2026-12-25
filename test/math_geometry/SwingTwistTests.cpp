#include <math/geometry/3d/SwingTwist.h>

#include <gtest/gtest.h>

TEST(SwingTwist, TellsTheTwistAndTheLeanOfATurnApart)
{
    const Quatf twist = Quatf::FromAxisAngle(Vec3d::Up(), 0.7f);
    const Quatf lean = Quatf::FromAxisAngle(Vec3d::Right(), 0.4f);
    EXPECT_NEAR(TwistAbout(lean * twist, Vec3d::Up()), 0.7f, 1e-4f);
    EXPECT_NEAR(SwingFrom(lean * twist, Vec3d::Up()), 0.4f, 1e-4f);
}

TEST(SwingTwist, ReadsTheSameTurnWrittenEitherWay)
{
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Right(), -2.5f);
    EXPECT_NEAR(TwistAbout(turn, Vec3d::Right()), -2.5f, 1e-4f);
    EXPECT_NEAR(TwistAbout(-turn, Vec3d::Right()), -2.5f, 1e-4f);
}
