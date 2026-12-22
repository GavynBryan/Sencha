// A drawn pose eased upright after its body crosses: docs/gameplay/camera.md, "Righting".

#include "../support/AngleBetween.h"

#include <world/transform/PoseLean.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>

namespace
{
constexpr double kDuration = 0.3;

const Quatf kTilt = Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f);
const Quatf kOtherTilt = Quatf::FromPitchYawRoll(-0.7f, 2.0f, 1.1f);
const Quatf kTurnAboutUp = Quatf::FromAxisAngle(Vec3d::Up(), 1.0f);
const Transform3f kEyeOnBody{ Vec3d(0.0f, 0.7f, 0.0f), Quatf::FromAxisAngle(Vec3d::Right(), -0.3f), Vec3d::One() };

// A body through `mapping` and kept standing.
BodyCrossing StandingThrough(const Quatf& mapping)
{
    return { .BodyRotationBefore = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f),
             .MappingRotation = mapping,
             .BodyTurn = Quatf::FromAxisAngle(Vec3d::Up(), 0.9f) };
}

TimedCrossing At(const Quatf& mapping, double seconds, std::uint32_t serial)
{
    return { .Crossing = StandingThrough(mapping), .Seconds = seconds, .Serial = serial };
}

// Measured from the body's position, in world space.
Transform3f DrawnFromBody(const Quatf& bodyRotation, const Transform3f& poseOnBody, const PoseLean& lean)
{
    const Transform3f placed{ bodyRotation.RotateVector(poseOnBody.Position), bodyRotation * poseOnBody.Rotation,
                              Vec3d::One() };
    return LeanedPose(placed, lean);
}

void ExpectSameLean(const PoseLean& a, const PoseLean& b)
{
    EXPECT_LT((a.Offset - b.Offset).Magnitude(), 1e-5f);
    EXPECT_LT(AngleBetween(a.Turn, b.Turn), 1e-3f);
}
} // namespace

TEST(PoseLean, WhatIsLeftFallsWithoutOvershootAndEndsExactly)
{
    const PoseLean lean{ .Offset = Vec3d(0.5f, -0.7f, 0.2f),
                         .Turn = Quatf::FromPitchYawRoll(0.2f, -0.4f, 2.9f) };
    const Vec3d along = lean.Offset.Normalized();
    const float whole = AngleBetween(lean.Turn, Quatf::Identity());
    const PoseLean start = EaseLean(lean, 0.0, 0.3);
    EXPECT_EQ(start.Offset, lean.Offset);
    EXPECT_LT(AngleBetween(start.Turn, lean.Turn), 1e-3f);

    float offsetLeft = lean.Offset.Magnitude();
    float turnLeft = whole;
    constexpr int kSteps = 100;
    for (int step = 1; step < kSteps; ++step)
    {
        const PoseLean left = EaseLean(lean, 0.3 * step / kSteps, 0.3);
        const float offset = left.Offset.Dot(along);
        const float turn = AngleBetween(left.Turn, Quatf::Identity());
        EXPECT_LT(offset, offsetLeft);
        EXPECT_GT(offset, 0.0f);
        EXPECT_NEAR(left.Offset.Magnitude(), offset, 1e-5f) << "in a straight line";
        EXPECT_LT(turn, turnLeft + 1e-4f);
        EXPECT_NEAR(turn / whole, offset / lean.Offset.Magnitude(), 2e-3f) << "on the same curve";
        offsetLeft = offset;
        turnLeft = turn;
    }
    // No speed at the end: the last hundredth covers almost nothing.
    EXPECT_LT(offsetLeft, 5e-4f);
    const PoseLean end = EaseLean(lean, 0.3, 0.3);
    EXPECT_EQ(end.Offset, Vec3d::Zero());
    EXPECT_EQ(end.Turn, Quatf::Identity());
    EXPECT_EQ(EaseLean(lean, 0.0, 0.0).Turn, Quatf::Identity());
}

TEST(PoseLean, AtTheCrossingThePoseIsWhereTheMappingCarriedIt)
{
    const PoseLean leans[] = { {},
                               { .Offset = Vec3d(0.2f, -0.4f, 0.1f),
                                 .Turn = Quatf::FromPitchYawRoll(0.3f, 0.2f, 1.0f) } };
    const Vec3d shift(0.3f, 0.6f, -0.2f);
    for (const Transform3f& poseOnBody : { Transform3f::Identity(), kEyeOnBody })
        for (const PoseLean& before : leans)
        {
            BodyCrossing crossing = StandingThrough(kTilt);
            crossing.BodyShift = shift;
            const Transform3f entering = DrawnFromBody(crossing.BodyRotationBefore, poseOnBody, before);
            const Transform3f leaving = DrawnFromBody(crossing.BodyTurn * crossing.BodyRotationBefore, poseOnBody,
                                                      LeanAfterCrossing(crossing, poseOnBody, before));
            EXPECT_LT((leaving.Position + shift - kTilt.RotateVector(entering.Position)).Magnitude(), 1e-5f);
            EXPECT_LT(AngleBetween(leaving.Rotation, kTilt * entering.Rotation), 1e-3f);
        }
}

TEST(LeanFollower, ACrossingWaitsUntilTheBodyIsDrawnPastIt)
{
    LeanFollower follower;
    EXPECT_FALSE(follower.IsLeaning());
    follower.QueueCrossing(At(kTilt, 1.0, 7), kEyeOnBody, kDuration);
    EXPECT_TRUE(follower.IsLeaning());

    follower.DrawCrossingsUpTo(6, Quatf::Identity());
    EXPECT_TRUE(follower.EaseTo(1.0, kDuration).IsSettled());
    EXPECT_EQ(follower.ShareLeft(), 0.0f);
    EXPECT_TRUE(follower.IsLeaning()) << "it still waits";

    follower.DrawCrossingsUpTo(7, Quatf::Identity());
    const PoseLean atCrossing = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {});
    ExpectSameLean(follower.EaseTo(1.0, kDuration), atCrossing);
    EXPECT_EQ(follower.ShareLeft(), 1.0f);
    ExpectSameLean(follower.EaseTo(1.1, kDuration), EaseLean(atCrossing, 0.1, kDuration));
    ExpectSameLean(follower.LeanAtCrossing(), atCrossing);

    EXPECT_TRUE(follower.EaseTo(1.31, kDuration).IsSettled());
    EXPECT_EQ(follower.ShareLeft(), 0.0f);
    EXPECT_FALSE(follower.IsLeaning());
}

TEST(LeanFollower, CrossingsAreDrawnInOrderAcrossAWrappedSerial)
{
    LeanFollower follower;
    follower.QueueCrossing(At(kTilt, 1.0, 0xffffffffu), kEyeOnBody, kDuration);
    follower.QueueCrossing(At(kOtherTilt, 1.1, 0), kEyeOnBody, kDuration);
    const PoseLean first = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {});
    const PoseLean second =
        LeanAfterCrossing(StandingThrough(kOtherTilt), kEyeOnBody, EaseLean(first, 1.1 - 1.0, kDuration));

    follower.DrawCrossingsUpTo(0xffffffffu, Quatf::Identity());
    ExpectSameLean(follower.EaseTo(1.05, kDuration), EaseLean(first, 1.05 - 1.0, kDuration));
    follower.DrawCrossingsUpTo(0, Quatf::Identity());
    ExpectSameLean(follower.EaseTo(1.1, kDuration), second);
}

TEST(LeanFollower, SeveralCrossingsPassedInOneFrameDrawOnlyTheLast)
{
    constexpr std::uint32_t kCrossings = 6;
    LeanFollower follower;
    PoseLean expected;
    for (std::uint32_t serial = 1; serial <= kCrossings; ++serial)
    {
        follower.QueueCrossing(At(kTilt, serial * 0.01, serial), kEyeOnBody, kDuration);
        expected = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, EaseLean(expected, 0.01, kDuration));
    }
    follower.DrawCrossingsUpTo(kCrossings, Quatf::Identity());
    ExpectSameLean(follower.EaseTo(kCrossings * 0.01, kDuration), expected);
}

TEST(LeanFollower, AMappingThatKeepsWorldUpStartsNothingAndCarriesWhatIsLeft)
{
    LeanFollower follower;
    follower.QueueCrossing(At(kTurnAboutUp, 1.0, 1), kEyeOnBody, kDuration);
    EXPECT_FALSE(follower.IsLeaning());

    follower.QueueCrossing(At(kTilt, 1.0, 2), kEyeOnBody, kDuration);
    follower.QueueCrossing(At(kTurnAboutUp, 1.1, 3), kEyeOnBody, kDuration);
    follower.DrawCrossingsUpTo(2, Quatf::Identity());
    const PoseLean before = follower.EaseTo(1.1, kDuration);
    follower.DrawCrossingsUpTo(3, Quatf::Identity());
    const PoseLean after = follower.EaseTo(1.1, kDuration);
    ExpectSameLean(after, { .Offset = kTurnAboutUp.RotateVector(before.Offset), .Turn = before.Turn });
}

TEST(LeanFollower, ATurnTheCallerDrewIsCarriedOnlyFromTheLeanBeingDrawn)
{
    const Quatf drewItself = Quatf::FromPitchYawRoll(0.1f, 0.6f, -0.2f);
    for (const bool firstIsDrawn : { true, false })
    {
        SCOPED_TRACE(firstIsDrawn);
        LeanFollower follower;
        follower.QueueCrossing(At(kTilt, 1.0, 1), kEyeOnBody, kDuration);
        if (firstIsDrawn)
            follower.DrawCrossingsUpTo(1, Quatf::Identity());
        follower.QueueCrossing(At(kOtherTilt, 1.1, 2), kEyeOnBody, kDuration, drewItself);

        PoseLean carried =
            EaseLean(LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {}), 1.1 - 1.0, kDuration);
        if (firstIsDrawn)
            carried.Turn = drewItself;
        follower.DrawCrossingsUpTo(2, Quatf::Identity());
        ExpectSameLean(follower.EaseTo(1.1, kDuration),
                       LeanAfterCrossing(StandingThrough(kOtherTilt), kEyeOnBody, carried));
    }
}

TEST(LeanFollower, APosePlacedElsewhereOnTheBodyIsFirstDrawnAsItWasCarried)
{
    Transform3f placedAfter = kEyeOnBody;
    placedAfter.Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.5f);
    const BodyCrossing crossing = StandingThrough(kTilt);
    LeanFollower follower;
    follower.QueueCrossing({ .Crossing = crossing, .Seconds = 1.0, .Serial = 1 }, kEyeOnBody, kDuration);
    follower.DrawCrossingsUpTo(1, placedAfter.Rotation.Conjugate() * kEyeOnBody.Rotation);

    const Transform3f drawn = DrawnFromBody(crossing.BodyTurn * crossing.BodyRotationBefore, placedAfter,
                                            follower.EaseTo(1.0, kDuration));
    EXPECT_LT(AngleBetween(drawn.Rotation, kTilt * crossing.BodyRotationBefore * kEyeOnBody.Rotation), 1e-3f);
}

TEST(LeanFollower, SettlingDropsTheLeanAndWhatWaits)
{
    LeanFollower follower;
    follower.QueueCrossing(At(kTilt, 1.0, 1), kEyeOnBody, kDuration);
    follower.DrawCrossingsUpTo(1, Quatf::Identity());
    ASSERT_FALSE(follower.EaseTo(1.1, kDuration).IsSettled());
    follower.QueueCrossing(At(kTilt, 1.1, 2), kEyeOnBody, kDuration);

    follower.Settle();
    EXPECT_FALSE(follower.IsLeaning());
    EXPECT_EQ(follower.ShareLeft(), 0.0f);
    follower.DrawCrossingsUpTo(2, Quatf::Identity());
    EXPECT_TRUE(follower.EaseTo(1.1, kDuration).IsSettled());
}
