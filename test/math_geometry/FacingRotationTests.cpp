#include <gtest/gtest.h>
#include <math/geometry/3d/FacingRotation.h>

#include <cmath>
#include <numbers>

namespace
{
constexpr float kPi = std::numbers::pi_v<float>;

Quatf Rolled(const Vec3d& direction, float roll)
{
    return FacingRotation(direction) * Quatf::FromAxisAngle(Vec3d::Forward(), roll);
}

void ExpectSameRotation(const Quatf& actual, const Quatf& expected)
{
    EXPECT_NEAR(std::abs(actual.Dot(expected)), 1.0f, 1e-5f);
}

struct Turn
{
    const char* Name;
    Vec3d Direction;
    float Roll;
    Vec3d Toward;
};
} // namespace

TEST(TurnFacingToward, TheCurrentForwardEndsOnTheDirectionWhateverTheRoll)
{
    const Turn turns[] = {
        { "same direction", Vec3d(0.0f, 0.0f, 1.0f), 0.7f, Vec3d(0.0f, 0.0f, 1.0f) },
        { "pure yaw", Vec3d(0.0f, 0.0f, 1.0f), 0.7f, Vec3d(1.0f, 0.0f, 0.0f) },
        { "pure pitch", Vec3d(0.0f, 0.0f, 1.0f), -1.2f, Vec3d(0.0f, 1.0f, 0.0f) },
        { "oblique", Vec3d(1.0f, 1.0f, 1.0f).Normalized(), 2.0f, Vec3d(-1.0f, 0.5f, 0.2f).Normalized() },
        { "anti-parallel", Vec3d(0.0f, 0.0f, 1.0f), 0.7f, Vec3d(0.0f, 0.0f, -1.0f) },
        { "anti-parallel off axis", Vec3d(1.0f, 2.0f, 3.0f).Normalized(), 1.1f, Vec3d(-1.0f, -2.0f, -3.0f).Normalized() },
    };
    for (const Turn& turn : turns)
    {
        SCOPED_TRACE(turn.Name);
        const Quatf turned = TurnFacingToward(Rolled(turn.Direction, turn.Roll), turn.Toward);
        const Vec3d forward = turned.RotateVector(Vec3d::Forward());
        EXPECT_NEAR(forward.X, turn.Toward.X, 1e-5f);
        EXPECT_NEAR(forward.Y, turn.Toward.Y, 1e-5f);
        EXPECT_NEAR(forward.Z, turn.Toward.Z, 1e-5f);
        EXPECT_NEAR(turned.Dot(turned), 1.0f, 1e-5f);
    }
}

TEST(TurnFacingToward, TheSameDirectionChangesNothing)
{
    const Quatf current = Rolled(Vec3d(1.0f, 1.0f, 0.0f).Normalized(), 0.9f);
    ExpectSameRotation(TurnFacingToward(current, current.RotateVector(Vec3d::Forward())), current);
}

TEST(TurnFacingToward, APureYawKeepsTheRoll)
{
    const Quatf current = Rolled(Vec3d::Forward(), 0.8f);
    const Quatf yaw = Quatf::FromAxisAngle(Vec3d::Up(), 0.6f);
    ExpectSameRotation(TurnFacingToward(current, yaw.RotateVector(Vec3d::Forward())), yaw * current);
}

TEST(TurnFacingToward, APurePitchKeepsTheRoll)
{
    const Quatf current = Rolled(Vec3d::Forward(), 0.8f);
    const Quatf pitch = Quatf::FromAxisAngle(Vec3d::Right(), -0.5f);
    ExpectSameRotation(TurnFacingToward(current, pitch.RotateVector(Vec3d::Forward())), pitch * current);
}

TEST(TurnFacingToward, FromTheFacingRotationAloneItIsTheShortestArc)
{
    const Vec3d direction = Vec3d(0.3f, -0.5f, 0.8f).Normalized();
    ExpectSameRotation(TurnFacingToward(Quatf::Identity(), direction), FacingRotation(direction));
}

TEST(TurnFacingToward, AnAntiParallelTurnIsAHalfTurnAboutTheCurrentUp)
{
    const Quatf current = Rolled(Vec3d(0.0f, 0.0f, 1.0f), 0.8f);
    const Quatf expected = Quatf::FromAxisAngle(current.RotateVector(Vec3d::Up()), kPi) * current;
    ExpectSameRotation(TurnFacingToward(current, Vec3d(0.0f, 0.0f, -1.0f)), expected);
}
