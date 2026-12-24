// A drawn pose eased upright after its body crosses: docs/gameplay/camera.md, "Righting".

#include "../support/AngleBetween.h"

#include <math/geometry/3d/RigidMapping.h>
#include <world/transform/PoseLean.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <optional>

namespace
{
constexpr double kDuration = 0.3;

constexpr float kEyePitch = -0.3f;
constexpr float kPitchPastTheCrossing = 0.5f;
constexpr float kYawBefore = 0.5f;
constexpr float kYawTurnedInCrossing = 0.9f;
constexpr float kLinkYaw = 1.0f;

const Quatf kTilt = Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f);
const Quatf kOtherTilt = Quatf::FromPitchYawRoll(-0.7f, 2.0f, 1.1f);
const Quatf kTurnAboutUp = Quatf::FromAxisAngle(Vec3d::Up(), kLinkYaw);
const PoseLean kLean{ .Offset = Vec3d(0.5f, -0.7f, 0.2f), .Turn = Quatf::FromPitchYawRoll(0.2f, -0.4f, 2.9f) };

Transform3f EyeOnBody(float pitch)
{
    return { Vec3d(0.0f, 0.7f, 0.0f), Quatf::FromAxisAngle(Vec3d::Right(), pitch), Vec3d::One() };
}

const Transform3f kEyeOnBody = EyeOnBody(kEyePitch);

// A body through `mapping` and kept standing.
BodyCrossing StandingThrough(const Quatf& mapping)
{
    const Quatf bodyTurn = Quatf::FromAxisAngle(Vec3d::Up(), kYawTurnedInCrossing);
    return { .BodyRotationBefore = Quatf::FromAxisAngle(Vec3d::Up(), kYawBefore),
             .MappingRotation = mapping,
             .BodyTurn = bodyTurn,
             .NeedsRighting = NeedsRighting(mapping, bodyTurn, Vec3d::Up()) };
}

TimedCrossing At(const Quatf& mapping, double time, std::uint32_t serial)
{
    return { .Crossing = StandingThrough(mapping), .Time = time, .Serial = serial };
}

// Measured from the body's position, in world space.
Transform3f DrawnFromBody(const Quatf& bodyRotation, const Transform3f& poseOnBody, const PoseLean& lean)
{
    const Transform3f placed{ bodyRotation.RotateVector(poseOnBody.Position), bodyRotation * poseOnBody.Rotation,
                              Vec3d::One() };
    return LeanedPose(placed, lean);
}

// Of a crossing the body is not drawn past yet.
bool Queue(LeanFollower& follower, const TimedCrossing& crossed, const std::optional<Quatf>& turnDrawn = std::nullopt)
{
    return follower.QueueCrossing(crossed, kEyeOnBody, kDuration, crossed.Serial - 1, turnDrawn);
}

// Of a pose placed where it was on the body in the frame before.
EasedLean EaseAt(LeanFollower& follower, double now, std::uint32_t drawnSerial)
{
    return follower.Ease(now, kDuration, drawnSerial, Quatf::Identity());
}

void ExpectSameLean(const PoseLean& a, const PoseLean& b)
{
    EXPECT_LT((a.Offset - b.Offset).Magnitude(), 1e-5f);
    EXPECT_LT(AngleBetween(a.Turn, b.Turn), 1e-3f);
}
} // namespace

TEST(PoseLean, WhatIsLeftFallsWithoutOvershootAndEndsExactly)
{
    const float wholeOffset = kLean.Offset.Magnitude();
    const float wholeTurn = AngleBetween(kLean.Turn, Quatf::Identity());
    const Vec3d along = kLean.Offset.Normalized();
    const PoseLean start = EaseLean(kLean, 0.0, kDuration);
    EXPECT_EQ(start.Offset, kLean.Offset);
    EXPECT_LT(AngleBetween(start.Turn, kLean.Turn), 1e-3f);

    float offsetLeft = wholeOffset;
    float turnLeft = wholeTurn;
    constexpr int kSteps = 100;
    for (int step = 1; step < kSteps; ++step)
    {
        const PoseLean left = EaseLean(kLean, kDuration * step / kSteps, kDuration);
        const float offset = left.Offset.Dot(along);
        const float turn = AngleBetween(left.Turn, Quatf::Identity());
        EXPECT_LT(offset, offsetLeft);
        EXPECT_GT(offset, 0.0f);
        EXPECT_NEAR(left.Offset.Magnitude(), offset, 1e-5f) << "in a straight line";
        EXPECT_LT(turn, turnLeft + 1e-4f);
        EXPECT_NEAR(turn / wholeTurn, offset / wholeOffset, 2e-3f) << "on the same curve";
        offsetLeft = offset;
        turnLeft = turn;
    }
    // No speed at the end: the last step covers a small part of what one at a steady speed would.
    constexpr float kMostOfASteadyStep = 0.05f;
    EXPECT_LT(offsetLeft, kMostOfASteadyStep * wholeOffset / kSteps);
    const PoseLean end = EaseLean(kLean, kDuration, kDuration);
    EXPECT_EQ(end.Offset, Vec3d::Zero());
    EXPECT_EQ(end.Turn, Quatf::Identity());
}

TEST(PoseLean, WithNoTimeToEaseInNothingIsEverLeft)
{
    for (const double duration : { 0.0, -1.0 })
        for (const double elapsed : { -2.0, -0.1, 0.0, 0.1 })
        {
            SCOPED_TRACE(::testing::Message() << elapsed << " of " << duration);
            EXPECT_EQ(ShareEasedOff(elapsed, duration), 1.0f);
            EXPECT_TRUE(EaseLean(kLean, elapsed, duration).IsSettled());
        }
}

TEST(PoseLean, AtTheCrossingThePoseIsWhereTheMappingCarriedIt)
{
    const Vec3d shift(0.3f, 0.6f, -0.2f);
    for (const Transform3f& poseOnBody : { Transform3f::Identity(), kEyeOnBody })
        for (const PoseLean& before : { PoseLean{}, kLean })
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
    EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 7)));
    EXPECT_TRUE(follower.IsLeaning());

    const EasedLean waiting = EaseAt(follower, 1.0, 6);
    EXPECT_TRUE(waiting.Lean.IsSettled());
    EXPECT_EQ(waiting.Left, 0.0f);
    EXPECT_TRUE(follower.IsLeaning()) << "it still waits";

    const PoseLean atCrossing = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {});
    const EasedLean first = EaseAt(follower, 1.0, 7);
    ExpectSameLean(first.Lean, atCrossing);
    ExpectSameLean(first.AtCrossing, atCrossing);
    EXPECT_EQ(first.Left, 1.0f);

    const EasedLean later = EaseAt(follower, 1.1, 7);
    ExpectSameLean(later.Lean, EaseLean(atCrossing, 0.1, kDuration));
    ExpectSameLean(later.AtCrossing, atCrossing);
    EXPECT_NEAR(later.Left, 1.0f - ShareEasedOff(0.1, kDuration), 1e-5f);

    const EasedLean over = EaseAt(follower, 1.0 + kDuration + 0.01, 7);
    EXPECT_TRUE(over.Lean.IsSettled());
    EXPECT_TRUE(over.AtCrossing.IsSettled());
    EXPECT_EQ(over.Left, 0.0f);
    EXPECT_FALSE(follower.IsLeaning());
}

TEST(LeanFollower, CrossingsAreDrawnInOrderAcrossAWrappedSerial)
{
    LeanFollower follower;
    EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 0xffffffffu)));
    EXPECT_TRUE(Queue(follower, At(kOtherTilt, 1.1, 0)));
    const PoseLean first = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {});
    const PoseLean second =
        LeanAfterCrossing(StandingThrough(kOtherTilt), kEyeOnBody, EaseLean(first, 0.1, kDuration));

    ExpectSameLean(EaseAt(follower, 1.05, 0xffffffffu).Lean, EaseLean(first, 0.05, kDuration));
    ExpectSameLean(EaseAt(follower, 1.1, 0).Lean, second);
}

TEST(LeanFollower, AFifthCrossingNotDrawnPastDropsThemAll)
{
    // With one of the four being eased, and with all of them waiting.
    for (const std::uint32_t drawnPast : { 0u, 1u })
    {
        SCOPED_TRACE(drawnPast);
        LeanFollower follower;
        EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 1)));
        (void)EaseAt(follower, 1.0, drawnPast);
        for (std::uint32_t serial = 2; serial <= LeanFollower::kMostCrossings; ++serial)
            EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, serial))) << serial;
        EXPECT_TRUE(follower.IsLeaning());

        EXPECT_FALSE(Queue(follower, At(kTilt, 1.0, LeanFollower::kMostCrossings + 1)));
        EXPECT_FALSE(follower.IsLeaning());
        EXPECT_TRUE(EaseAt(follower, 1.0, LeanFollower::kMostCrossings + 1).Lean.IsSettled());
        EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, LeanFollower::kMostCrossings + 2))) << "and it can lean again";
    }
}

// More than kMostCrossings of them: what a body is drawn past takes no room.
TEST(LeanFollower, SeveralCrossingsPassedInOneFrameDrawOnlyTheLast)
{
    constexpr std::uint32_t kCrossings = 6;
    constexpr double kBetween = 0.01;
    LeanFollower follower;
    PoseLean expected;
    for (std::uint32_t serial = 1; serial <= kCrossings; ++serial)
    {
        EXPECT_TRUE(follower.QueueCrossing(At(kTilt, serial * kBetween, serial), kEyeOnBody, kDuration, kCrossings));
        expected = LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, EaseLean(expected, kBetween, kDuration));
    }
    ExpectSameLean(EaseAt(follower, kCrossings * kBetween, kCrossings).Lean, expected);
}

// As a part's is when its machine is told only of its body's: drawn past each crossing under the serial it had.
TEST(LeanFollower, TwoCrossingsUnderOneSerialEachCarryWhatIsDrawn)
{
    constexpr std::uint32_t kNeverTold = 3;
    constexpr double kAgainAt = 0.1;
    LeanFollower follower;
    const auto queue = [&](const TimedCrossing& crossed) {
        return follower.QueueCrossing(crossed, kEyeOnBody, kDuration, kNeverTold);
    };
    ASSERT_TRUE(queue(At(kTilt, 0.0, kNeverTold)));
    const PoseLean left = EaseAt(follower, kAgainAt, kNeverTold).Lean;
    ASSERT_FALSE(left.IsSettled());

    ASSERT_TRUE(queue(At(kOtherTilt, kAgainAt, kNeverTold)));
    ExpectSameLean(EaseAt(follower, kAgainAt, kNeverTold).Lean,
                   LeanAfterCrossing(StandingThrough(kOtherTilt), kEyeOnBody, left));
    EXPECT_TRUE(EaseAt(follower, kAgainAt + kDuration, kNeverTold).Lean.IsSettled());
}

TEST(LeanFollower, AMappingThatKeepsWorldUpStartsNothingAndCarriesWhatIsLeft)
{
    LeanFollower follower;
    EXPECT_TRUE(Queue(follower, At(kTurnAboutUp, 1.0, 1)));
    EXPECT_FALSE(follower.IsLeaning());

    EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 2)));
    EXPECT_TRUE(Queue(follower, At(kTurnAboutUp, 1.1, 3)));
    const PoseLean before = EaseAt(follower, 1.1, 2).Lean;
    const PoseLean after = EaseAt(follower, 1.1, 3).Lean;
    ExpectSameLean(after, { .Offset = kTurnAboutUp.RotateVector(before.Offset), .Turn = before.Turn });
}

TEST(LeanFollower, ATurnTheCallerDrewIsCarriedOnlyFromTheLeanBeingDrawn)
{
    const Quatf drewItself = Quatf::FromPitchYawRoll(0.1f, 0.6f, -0.2f);
    for (const bool firstIsDrawn : { true, false })
    {
        SCOPED_TRACE(firstIsDrawn);
        LeanFollower follower;
        EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 1)));
        if (firstIsDrawn)
            (void)EaseAt(follower, 1.0, 1);
        EXPECT_TRUE(Queue(follower, At(kOtherTilt, 1.1, 2), drewItself));

        PoseLean carried = EaseLean(LeanAfterCrossing(StandingThrough(kTilt), kEyeOnBody, {}), 0.1, kDuration);
        if (firstIsDrawn)
            carried.Turn = drewItself;
        ExpectSameLean(EaseAt(follower, 1.1, 2).Lean,
                       LeanAfterCrossing(StandingThrough(kOtherTilt), kEyeOnBody, carried));
    }
}

TEST(LeanFollower, APosePlacedElsewhereOnTheBodyIsFirstDrawnAsItWasCarried)
{
    const Transform3f placedAfter = EyeOnBody(kPitchPastTheCrossing);
    const BodyCrossing crossing = StandingThrough(kTilt);
    LeanFollower follower;
    EXPECT_TRUE(Queue(follower, { .Crossing = crossing, .Time = 1.0, .Serial = 1 }));
    const EasedLean first =
        follower.Ease(1.0, kDuration, 1, placedAfter.Rotation.Conjugate() * kEyeOnBody.Rotation);

    const Transform3f drawn =
        DrawnFromBody(crossing.BodyTurn * crossing.BodyRotationBefore, placedAfter, first.Lean);
    EXPECT_LT(AngleBetween(drawn.Rotation, kTilt * crossing.BodyRotationBefore * kEyeOnBody.Rotation), 1e-3f);
}

TEST(LeanFollower, DroppingForgetsTheLeanAndWhatWaits)
{
    LeanFollower follower;
    EXPECT_TRUE(Queue(follower, At(kTilt, 1.0, 1)));
    ASSERT_FALSE(EaseAt(follower, 1.1, 1).Lean.IsSettled());
    EXPECT_TRUE(Queue(follower, At(kTilt, 1.1, 2)));

    follower.Drop();
    EXPECT_FALSE(follower.IsLeaning());
    EXPECT_TRUE(EaseAt(follower, 1.1, 2).Lean.IsSettled());
}
