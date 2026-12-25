// An aim turned by any rotation points where the rotation carries it, and turns back.

#include <gtest/gtest.h>
#include <math/Angle.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/RigidMapping.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;
constexpr PitchLimits kNeck{ -1.4f, 1.4f };

Vec3d DirectionOf(const AimAngles& aim)
{
    return Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f).RotateVector(Vec3d::Forward());
}

std::vector<Quatf> RotationsOverTheSphere()
{
    std::vector<Quatf> rotations;
    for (const Vec3d& axis : { Vec3d(1, 0, 0), Vec3d(0, 0, 1), Vec3d(0, 1, 0), Vec3d(1, 1, 0), Vec3d(0, 1, -1),
                               Vec3d(1, 2, 3), Vec3d(-3, 1, 0.5f) })
        for (int degrees = -180; degrees <= 180; degrees += 15)
            rotations.push_back(Quatf::FromAxisAngle(axis.Normalized(), ToRadians(static_cast<float>(degrees))));
    return rotations;
}

template <typename Visit>
void ForEachAim(float steepestDegrees, const Visit& visit)
{
    for (int pitch = -90; pitch <= 90; pitch += 5)
        if (std::abs(static_cast<float>(pitch)) <= steepestDegrees)
            for (int yaw = -540; yaw < 540; yaw += 30)
                visit(AimAngles{ ToRadians(static_cast<float>(yaw)), ToRadians(static_cast<float>(pitch)) });
}

std::string Describe(const AimAngles& aim, const Quatf& turn)
{
    return "yaw " + std::to_string(aim.Yaw) + " pitch " + std::to_string(aim.Pitch) + " by (" + std::to_string(turn.X)
        + ", " + std::to_string(turn.Y) + ", " + std::to_string(turn.Z) + ", " + std::to_string(turn.W) + ")";
}
} // namespace

TEST(TurnAim, TheDirectionIsCarriedWholeOverTheSphere)
{
    for (const Quatf& rotation : RotationsOverTheSphere())
        ForEachAim(90.0f, [&](const AimAngles& aim) {
            const TurnedAim turned = TurnAim(aim, rotation);
            const Vec3d expected = rotation.RotateVector(DirectionOf(aim));
            ASSERT_LT((DirectionOf(turned.Aim) - expected).Magnitude(), 2e-5f) << Describe(aim, rotation);
            ASSERT_LE(std::abs(turned.YawChange), kHalfTurn + 2e-3f) << Describe(aim, rotation);
            ASSERT_NEAR(turned.Aim.Yaw, aim.Yaw + turned.YawChange, 1e-5f);
        });
}

TEST(TurnAim, TurnedBackItIsTheAimItWas)
{
    for (const Quatf& rotation : RotationsOverTheSphere())
        ForEachAim(80.0f, [&](const AimAngles& aim) {
            const AimAngles before = AimBeforeTurn(aim, rotation);
            ASSERT_LE(std::abs(before.Pitch), kHalfTurn / 2.0f + 1e-6f);
            const TurnedAim again = TurnAim(before, rotation, kNeck);
            // Steep aims spread a rounded direction over more yaw.
            ASSERT_NEAR(again.Aim.Yaw, aim.Yaw, 2e-5f / std::cos(aim.Pitch)) << Describe(aim, rotation);
            ASSERT_NEAR(again.Aim.Pitch, aim.Pitch, 2e-5f) << Describe(aim, rotation);
        });
}

// A player holding the look all the way down, framed back through a crossing in 16 bits of pitch.
TEST(TurnAim, AnAimHeldAtTheLimitKeepsItsYawWhenRoundingCarriesItOver)
{
    constexpr float kWireStep = 5.0e-5f;
    for (const Quatf& rotation : RotationsOverTheSphere())
        for (const float pitch : { kNeck.Min, kNeck.Max })
            for (const float error : { -kWireStep, kWireStep })
                for (float yaw = -3.0f; yaw < 3.1f; yaw += 0.5f)
                {
                    const AimAngles aim{ yaw, pitch };
                    AimAngles before = AimBeforeTurn(aim, rotation);
                    before.Pitch += error;
                    const AimAngles again = TurnAim(before, rotation, kNeck).Aim;
                    ASSERT_NEAR(again.Yaw, yaw, 1e-2f) << Describe(aim, rotation);
                    ASSERT_NEAR(again.Pitch, pitch, 1e-4f) << Describe(aim, rotation);
                }
}

TEST(TurnAim, PastTheLimitThePitchStopsAndTheYawIsTheCarriedUpVectors)
{
    int clamped = 0;
    for (const Quatf& rotation : RotationsOverTheSphere())
        ForEachAim(80.0f, [&](const AimAngles& aim) {
            const TurnedAim free = TurnAim(aim, rotation);
            const TurnedAim held = TurnAim(aim, rotation, kNeck);
            ASSERT_LE(std::abs(held.Aim.Pitch), kNeck.Max);
            if (std::abs(free.Aim.Pitch) <= kNeck.Max)
            {
                ASSERT_EQ(held.Aim.Yaw, free.Aim.Yaw);
                ASSERT_EQ(held.Aim.Pitch, free.Aim.Pitch);
                return;
            }
            ++clamped;
            ASSERT_EQ(std::abs(held.Aim.Pitch), kNeck.Max);
            // Looking up, the top of the head points away from where the eyes face.
            const Vec3d up = (rotation * Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f)).RotateVector(Vec3d::Up());
            const Vec3d facing = DirectionOf({ held.Aim.Yaw, 0.0f });
            const float along = facing.X * up.X + facing.Z * up.Z;
            ASSERT_NEAR(std::abs(along), std::hypot(up.X, up.Z), 1e-4f) << Describe(aim, rotation);
            ASSERT_LT(along * free.Aim.Pitch, 0.0f) << Describe(aim, rotation);
        });
    EXPECT_GT(clamped, 100);
}

// Looking down into a floor whose link opens in a wall: facing on out of the wall, and level.
TEST(TurnAim, StraightDownThroughAFloorLooksStraightOutOfTheWall)
{
    const Quatf floorToWall = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    const TurnedAim out = TurnAim({ 0.0f, ToRadians(-90.0f) }, floorToWall, kNeck);
    EXPECT_NEAR(out.Aim.Pitch, 0.0f, 1e-5f);
    EXPECT_NEAR(std::remainder(out.Aim.Yaw, 2.0f * kHalfTurn), 0.0f, 1e-5f);
}

TEST(TurnAim, ARotationThatKeepsWorldUpOnlyAddsItsTurn)
{
    for (int degrees = -180; degrees <= 180; degrees += 15)
    {
        const Quatf rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(static_cast<float>(degrees)));
        const float turn = YawOfRotation(rotation);
        ForEachAim(80.0f, [&](const AimAngles& aim) {
            const TurnedAim turned = TurnAim(aim, rotation, kNeck);
            ASSERT_EQ(turned.YawChange, turn);
            ASSERT_EQ(turned.Aim.Yaw, aim.Yaw + turn);
            ASSERT_EQ(turned.Aim.Pitch, aim.Pitch);
        });
    }
}

TEST(TurnAim, CrossingsOneAfterAnotherPointWhereTheirProductDoes)
{
    const Quatf first = Quatf::FromAxisAngle(Vec3d(1, 0, 0), ToRadians(60.0f));
    const Quatf second = Quatf::FromAxisAngle(Vec3d(0, 1, 2).Normalized(), ToRadians(110.0f));
    ForEachAim(90.0f, [&](const AimAngles& aim) {
        const Vec3d inTwo = DirectionOf(TurnAim(TurnAim(aim, first).Aim, second).Aim);
        const Vec3d inOne = DirectionOf(TurnAim(aim, second * first).Aim);
        ASSERT_LT((inTwo - inOne).Magnitude(), 3e-5f) << Describe(aim, second * first);
    });
}

TEST(PoseMapping, TakesTheCentreWhereTheMappingDoesAndKeepsWorldUp)
{
    const Vec3d centre{ 3.0f, -2.0f, 7.0f };
    for (const Quatf& rotation : RotationsOverTheSphere())
    {
        const Transform3f mapping{ Vec3d(11.0f, 5.0f, -4.0f), rotation, Vec3d::One() };
        const Transform3f upright = PoseMappingAbout(mapping, centre, 0.7f, Vec3d::Up());
        EXPECT_LT((upright.TransformPoint(centre) - mapping.TransformPoint(centre)).Magnitude(), 1e-4f);
        EXPECT_TRUE(KeepsWorldUp(upright.Rotation));
        if (KeepsWorldUp(mapping.Rotation))
        {
            EXPECT_EQ(upright, mapping) << "bit for bit";
        }
    }
}

TEST(AimAngles, AnAimAlongADirectionPointsThatWay)
{
    for (const Vec3d& direction : { Vec3d(0, 0, -1), Vec3d(1, 0, 0), Vec3d(-2, 3, 1), Vec3d(0, -1, 0), Vec3d(0.1f, 9, 0.2f) })
    {
        const Vec3d pointed = DirectionOf(AimAlong(direction));
        EXPECT_NEAR((pointed - direction.Normalized()).Magnitude(), 0.0f, 1.0e-4f) << direction.X << " " << direction.Y;
    }
}

TEST(AimAngles, AStepTurnsTheShorterWayRoundAndNoFurtherThanItMay)
{
    const AimAngles from{ .Yaw = kHalfTurn - 0.1f, .Pitch = 0.0f };
    const AimAngles across{ .Yaw = -kHalfTurn + 0.1f, .Pitch = 0.3f };
    const AimAngles part = StepAim(from, across, 0.05f);
    EXPECT_NEAR(part.Yaw, kHalfTurn - 0.05f, 1.0e-5f);
    EXPECT_NEAR(part.Pitch, 0.05f, 1.0e-6f);
    const AimAngles whole = StepAim(from, across, 1.0f);
    EXPECT_NEAR(whole.Yaw, kHalfTurn + 0.1f, 1.0e-5f) << "counted on, not folded back";
    EXPECT_NEAR(whole.Pitch, 0.3f, 1.0e-6f);
}
