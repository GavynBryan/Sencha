// A thrown thing comes down through the point it was thrown at, by the flatter of the two ways there.

#include <gtest/gtest.h>
#include <math/geometry/3d/ThrowAngle.h>

#include <cmath>
#include <numbers>

namespace
{
struct Throw
{
    float Level, Rise, Speed, Gravity;
};

void ExpectPassesThroughItsPoint(const Throw& at)
{
    SCOPED_TRACE(testing::Message() << at.Level << " m off, " << at.Rise << " m up, at " << at.Speed << " m/s, gravity "
                                    << at.Gravity);
    const ThrowAngle found = ThrowAngleTo(at.Level, at.Rise, at.Speed, at.Gravity);
    const float t = found.Seconds;
    EXPECT_NEAR(at.Speed * std::cos(found.Pitch) * t, at.Level, 0.01f);
    EXPECT_NEAR(at.Speed * std::sin(found.Pitch) * t - 0.5f * at.Gravity * t * t, at.Rise, 0.01f);
}
}

TEST(ThrowAngle, PassesThroughThePointItIsThrownAt)
{
    for (const Throw& at : { Throw{ 10, 0, 20, 9.81f }, Throw{ 10, 3, 20, 9.81f }, Throw{ 10, -6, 20, 9.81f },
                             Throw{ 30, 2, 25, 9.81f }, Throw{ 100, 0, 900, 9.81f }, Throw{ 10, 3, 20, 0 },
                             Throw{ 200, -40, 60, 1.6f } })
        ExpectPassesThroughItsPoint(at);
}

TEST(ThrowAngle, WithNoGravityPointsStraightAtIt)
{
    const ThrowAngle found = ThrowAngleTo(4.0f, 3.0f, 10.0f, 0.0f);
    EXPECT_FLOAT_EQ(found.Pitch, std::atan2(3.0f, 4.0f));
    EXPECT_FLOAT_EQ(found.Seconds, 0.5f);
}

TEST(ThrowAngle, IsTheFlatterOfTheTwo)
{
    EXPECT_LT(ThrowAngleTo(20.0f, 0.0f, 20.0f, 9.81f).Pitch, std::numbers::pi_v<float> / 4.0f);
}

TEST(ThrowAngle, OutOfReachIsThrownFar)
{
    const ThrowAngle found = ThrowAngleTo(1000.0f, 0.0f, 20.0f, 9.81f);
    EXPECT_GT(found.Pitch, 0.0f);
    EXPECT_LE(found.Pitch, std::numbers::pi_v<float> / 4.0f);
    EXPECT_TRUE(std::isfinite(found.Seconds));
}

TEST(ThrowAngle, StraightUpDownAndAtItselfHaveAnAnswer)
{
    EXPECT_FLOAT_EQ(ThrowAngleTo(0.0f, 5.0f, 20.0f, 9.81f).Pitch, std::numbers::pi_v<float> / 2.0f);
    EXPECT_FLOAT_EQ(ThrowAngleTo(0.0f, -5.0f, 20.0f, 9.81f).Pitch, -std::numbers::pi_v<float> / 2.0f);
    EXPECT_EQ(ThrowAngleTo(0.0f, 0.0f, 20.0f, 9.81f).Seconds, 0.0f);
}
