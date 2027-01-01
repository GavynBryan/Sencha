// What each edit of a spline makes of it.

#include "document/SplineAuthoring.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace
{
void ExpectNear(const Vec3d& actual, const Vec3d& expected, float within = 1e-4f)
{
    EXPECT_LE((actual - expected).Magnitude(), within) << actual.X << ", " << actual.Y << ", " << actual.Z;
}

SplineForm Corner()
{
    return { .Knots = { { .Position = Vec3d(0, 0, 0) }, { .Position = Vec3d(6, 0, 0) }, { .Position = Vec3d(6, 0, 6) } } };
}

constexpr SplineGrip kLeaveMiddle{ 1, SplineGripPart::Leave };
} // namespace

TEST(SplineAuthoring, ThereIsAHandleOnlyWhereThereIsACurveToBend)
{
    SplineForm spline = Corner();
    EXPECT_EQ(SplineGrips(spline).size(), 3u + 4u);
    spline.Closed = true;
    EXPECT_EQ(SplineGrips(spline).size(), 3u + 6u);
    EXPECT_EQ(SplineGrips({ .Knots = { SplineKnot{} }, .Closed = true }).size(), 1u);
    EXPECT_TRUE(SplineGrips({}).empty());
}

TEST(SplineAuthoring, AHandleOfAStraightPointIsAThirdOfTheWayAndBringsTheOtherAlongWhenPulled)
{
    const SplineForm spline = Corner();
    ExpectNear(SplineGripPlace(spline, kLeaveMiddle), Vec3d(6, 0, 2));
    const SplineForm bent = WithGripAt(spline, kLeaveMiddle, Vec3d(8, 0, 2), false);
    ExpectNear(bent.Knots[1].Leave, Vec3d(2, 0, 2));
    ExpectNear(bent.Knots[1].Arrive, Vec3d(-1, 0, -1).Normalized() * 2.0f);
}

TEST(SplineAuthoring, AHandlePulledAloneMakesACornerThatStaysOne)
{
    const SplineForm corner = WithGripAt(Corner(), kLeaveMiddle, Vec3d(8, 0, 2), true);
    EXPECT_EQ(corner.Knots[1].Arrive, Vec3d::Zero());
    const SplineForm pulled = WithGripAt(corner, kLeaveMiddle, Vec3d(9, 0, 1), false);
    EXPECT_EQ(pulled.Knots[1].Arrive, Vec3d::Zero());
}

TEST(SplineAuthoring, AHandlePutBackOnItsPointIsGoneAndTheOtherStays)
{
    const SplineForm bent = WithGripAt(Corner(), kLeaveMiddle, Vec3d(8, 0, 2), false);
    const SplineForm back = WithGripAt(bent, kLeaveMiddle, bent.Knots[1].Position, false);
    EXPECT_EQ(back.Knots[1].Leave, Vec3d::Zero());
    EXPECT_EQ(back.Knots[1].Arrive, bent.Knots[1].Arrive);
}

TEST(SplineAuthoring, AnEndHasNoOtherHandleToBringAlong)
{
    const SplineForm bent = WithGripAt(Corner(), { 0, SplineGripPart::Leave }, Vec3d(0, 0, 3), false);
    EXPECT_EQ(bent.Knots[0].Arrive, Vec3d::Zero());
}

TEST(SplineAuthoring, AddedSmoothlyTheLastPointIsBentUnlessItHasHandles)
{
    const SplineForm line{ .Knots = { { .Position = Vec3d(0, 0, 0) }, { .Position = Vec3d(6, 0, 0) } } };
    const SplineForm smooth = WithPointAdded(line, Vec3d(6, 0, 6), true);
    EXPECT_LT(smooth.Knots[1].Arrive.Dot(smooth.Knots[1].Leave), 0.0f);
    EXPECT_NEAR(smooth.Knots[1].Leave.Magnitude(), 2.0f, 1e-4f);
    EXPECT_EQ(WithPointAdded(line, Vec3d(6, 0, 6), false).Knots[1].Leave, Vec3d::Zero());

    SplineForm shaped = line;
    shaped.Knots[1].Arrive = Vec3d(0, 0, -1);
    EXPECT_EQ(WithPointAdded(shaped, Vec3d(6, 0, 6), true).Knots[1], shaped.Knots[1]);
    // There and back again: no way through to bend along.
    EXPECT_EQ(WithPointAdded(line, Vec3d(0, 0, 0), true).Knots[1].Leave, Vec3d::Zero());
}

TEST(SplineAuthoring, APointPutOnTheCurveLeavesItWhereItWas)
{
    SplineForm spline = WithGripAt(Corner(), kLeaveMiddle, Vec3d(9, 0, 3), false);
    spline.Closed = true;
    spline.Knots[2].RollDegrees = 40.0f;
    for (std::size_t stretch = 0; stretch < 3; ++stretch)
    {
        const CubicBezier was = SplineStretchAt(spline, stretch);
        const SplineForm split = WithPointWithin(spline, stretch, 0.25f);
        ASSERT_EQ(split.Knots.size(), 4u);
        for (const float t : { 0.0f, 0.3f, 0.7f, 1.0f })
        {
            ExpectNear(SplineStretchAt(split, stretch).PointAt(t), was.PointAt(0.25f * t));
            ExpectNear(SplineStretchAt(split, stretch + 1).PointAt(t), was.PointAt(0.25f + 0.75f * t));
        }
    }
    EXPECT_NEAR(WithPointWithin(spline, 1, 0.25f).Knots[2].RollDegrees, 10.0f, 1e-4f);
}

TEST(SplineAuthoring, APointPutOnAStraightStretchHasNoHandles)
{
    const SplineForm split = WithPointWithin(Corner(), 0, 0.5f);
    for (const SplineKnot& knot : split.Knots)
        EXPECT_TRUE(knot.Arrive == Vec3d::Zero() && knot.Leave == Vec3d::Zero());
    ExpectNear(split.Knots[1].Position, Vec3d(3, 0, 0));
}

TEST(SplineAuthoring, APointWhereAClosedOneJoinsRollsTheShorterWayToo)
{
    SplineForm spline{ .Knots = { {}, { .Position = Vec3d(4, 0, 0) }, { .Position = Vec3d(4, 0, 4), .RollDegrees = 350.0f } },
                       .Closed = true };
    spline = WithPointWithin(std::move(spline), 2, 0.5f);
    ASSERT_EQ(spline.Knots.size(), 4u);
    EXPECT_FLOAT_EQ(spline.Knots[3].RollDegrees, 355.0f);
}
