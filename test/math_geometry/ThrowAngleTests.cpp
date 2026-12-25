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
                             Throw{ 200, -40, 60, 1.6f }, Throw{ 0, 15, 20, 9.81f }, Throw{ 0, -15, 20, 9.81f },
                             Throw{ 10, 3, 20, -9.81f } })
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

TEST(ThrowAngle, OutOfReachGoesAsFarAsAnyThrowTheSameWay)
{
    // How far along the line to its point a throw at this pitch comes down on that line.
    const auto carries = [](const Throw& at, float pitch) {
        const float slope = at.Rise / at.Level;
        const float seconds = 2.0f * at.Speed * (std::sin(pitch) - std::cos(pitch) * slope) / at.Gravity;
        return at.Speed * std::cos(pitch) * seconds;
    };
    for (const Throw& at : { Throw{ 60, 0, 20, 9.81f }, Throw{ 1000, 0, 20, 9.81f }, Throw{ 60, 40, 20, 9.81f },
                             Throw{ 200, -100, 20, 9.81f }, Throw{ 60, 20, 20, -9.81f } })
    {
        SCOPED_TRACE(testing::Message() << at.Level << " m off, " << at.Rise << " m up, gravity " << at.Gravity);
        const ThrowAngle found = ThrowAngleTo(at.Level, at.Rise, at.Speed, at.Gravity);
        const float distance = carries(at, found.Pitch);
        for (float pitch = -1.5f; pitch < 1.5f; pitch += 0.01f)
            EXPECT_LE(carries(at, pitch), distance + 0.01f) << "a throw at " << pitch;
        EXPECT_NEAR(at.Speed * std::cos(found.Pitch) * found.Seconds, distance, 0.01f);
    }
}

TEST(ThrowAngle, ChangesLittleAcrossTheEndOfItsReach)
{
    const float reach = 20.0f * 20.0f / 9.81f;
    const ThrowAngle within = ThrowAngleTo(reach * 0.9999f, 0.0f, 20.0f, 9.81f);
    const ThrowAngle beyond = ThrowAngleTo(reach * 1.0001f, 0.0f, 20.0f, 9.81f);
    EXPECT_NEAR(within.Pitch, beyond.Pitch, 0.02f);
    EXPECT_NEAR(within.Seconds, beyond.Seconds, 0.05f);
}

TEST(ThrowAngle, StraightUpDownAndAtItselfHaveAnAnswer)
{
    EXPECT_FLOAT_EQ(ThrowAngleTo(0.0f, 5.0f, 20.0f, 9.81f).Pitch, std::numbers::pi_v<float> / 2.0f);
    EXPECT_FLOAT_EQ(ThrowAngleTo(0.0f, -5.0f, 20.0f, 9.81f).Pitch, -std::numbers::pi_v<float> / 2.0f);
    EXPECT_EQ(ThrowAngleTo(0.0f, 0.0f, 20.0f, 9.81f).Seconds, 0.0f);
}
