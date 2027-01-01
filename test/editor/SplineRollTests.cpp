// A spline's roll, turned by the knob that stands on each point.

#include "ObjectHandlesFixture.h"

#include "document/SplineAuthoring.h"

#include <math/Angle.h>

#include <cmath>

namespace
{
constexpr float kWithinDegrees = 3.0f; // a pixel of this view

class SplineRollTest : public ObjectHandlesTest
{
protected:
    void SetUp() override
    {
        ObjectHandlesTest::SetUp();
        See(ViewportOrientation::Front);
        Track = Scene().CreateEntity(Vec3d::Zero());
        WriteSplineForm(Scene(), Track, { .Knots = { {}, { .Position = Vec3d(0, 0, -5), .RollDegrees = 30.0f } } });
        SelectEntity(Track);
    }

    float RollOfFirst() { return SplineFormOf(Scene().GetRegistry().Components, Track)->Knots[0].RollDegrees; }
    // Where the first point's knob is at a roll, seen from in front of it.
    Vec3d KnobAt(float degrees)
    {
        const float reach = Shown().Knobs.at(0).World.Magnitude();
        return Vec3d(std::sin(ToRadians(degrees)), std::cos(ToRadians(degrees)), 0.0f) * reach;
    }

    EntityId Track{};
};
} // namespace

TEST_F(SplineRollTest, AKnobStandsUpFromEachPointTurnedAsFarAsItIsRolled)
{
    const HandleMarks marks = Shown();
    ASSERT_EQ(marks.Knobs.size(), 2u);
    EXPECT_NEAR(ToDegrees(std::atan2(marks.Knobs[0].World.X, marks.Knobs[0].World.Y)), 0.0f, 0.1f);
    EXPECT_NEAR(ToDegrees(std::atan2(marks.Knobs[1].World.X, marks.Knobs[1].World.Y)), 30.0f, 0.1f) << "clockwise, seen along it";
}

TEST_F(SplineRollTest, ADragPastAWholeTurnGoesOnAndIsOneStep)
{
    const Vec3d top = KnobAt(0.0f);
    Press(top);
    for (int degrees = 30; degrees <= 450; degrees += 30)
        Move(KnobAt(static_cast<float>(degrees)));
    EXPECT_NEAR(RollOfFirst(), 450.0f, kWithinDegrees);
    Release(KnobAt(450.0f));
    EXPECT_NEAR(RollOfFirst(), 450.0f, kWithinDegrees);
    Commands.Undo();
    EXPECT_EQ(RollOfFirst(), 0.0f);
}

TEST_F(SplineRollTest, EscapePutsTheRollBack)
{
    DragTo(KnobAt(0.0f), KnobAt(-60.0f));
    EXPECT_NEAR(RollOfFirst(), -60.0f, kWithinDegrees);
    Escape();
    EXPECT_EQ(RollOfFirst(), 0.0f);
}

TEST_F(SplineRollTest, SeenFromTheSideThereIsNoKnob)
{
    See(ViewportOrientation::Top);
    EXPECT_TRUE(Shown().Knobs.empty());
}
