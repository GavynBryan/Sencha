// The stops of a spline, named, placed and slid along it by hand.

#include "ObjectHandlesFixture.h"

#include "document/SplineStopsAuthoring.h"

#include <spline/Spline.h>
#include <spline/SplineStops.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace
{
class SplineStopsAuthoringTest : public ObjectHandlesTest
{
protected:
    void SetUp() override
    {
        ObjectHandlesTest::SetUp();
        Track = Scene().CreateEntity(Vec3d(0, 2, 0));
        SetSpline(Entities(), Track, std::vector<SplineKnot>{ {}, { .Position = Vec3d(0, 0, -8) } }, false);
        Entities().AddComponent(Track, SplineStops{});
        SelectEntity(Track);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    SplineStopList Stops() { return SplineStopListOf(Entities(), Track); }
    void Add() { ASSERT_EQ(Inspector.Act("SplineStops:stops", "add", {}), PropertyEditResult::Applied); }
    PropertyEditResult Give(std::string_view key, std::string_view value)
    {
        return Inspector.CommitEdit("SplineStops:stops." + std::string(key), value);
    }
    ViewportAffordanceOutput Shown()
    {
        ViewportAffordanceOutput output;
        Workspace.Affordances->Build(output);
        return output;
    }
    // The handle of the stop named `key`, which stands on its pole below the label.
    PointEditTarget HandleOf(std::string_view key)
    {
        const ViewportAffordanceOutput shown = Shown();
        const auto label = std::ranges::find(shown.Labels, key, &LabelRequest::Text);
        EXPECT_NE(label, shown.Labels.end());
        const auto nearest = std::ranges::min_element(shown.Points, {}, [&](const PointEditTarget& point) {
            return (point.World - label->World).Magnitude();
        });
        return *nearest;
    }

    EntityId Track;
};
} // namespace

TEST_F(SplineStopsAuthoringTest, EachOneAddedStandsInTheLongestWayLeftAndCanBeUndone)
{
    Add();
    Add();
    Add();
    const SplineStopList stops = Stops();
    ASSERT_EQ(stops.size(), 3u);
    EXPECT_NEAR(stops[0].Position.Z, -4.0f, 1e-3f);
    EXPECT_NEAR(stops[1].Position.Z + stops[2].Position.Z, -8.0f, 1e-2f) << "one on each side";
    EXPECT_GT(stops[0].WaitSeconds, 0.0f);
    Commands.Undo();
    EXPECT_EQ(Stops().size(), 2u);
}

TEST_F(SplineStopsAuthoringTest, RoundAClosedSplineTheLongestWayMayGoPastItsFirstPoint)
{
    SetSpline(Entities(), Track, std::vector<SplineKnot>{ {}, { .Position = Vec3d(0, 0, -8) } }, true);
    SetSplineStops(Entities(), Track, SplineStopList{ { .Key = "far", .Position = Vec3d(0, 0, -8) } });
    Add();
    EXPECT_NEAR(Stops()[1].Position.Z, 0.0f, 1e-3f);
}

TEST_F(SplineStopsAuthoringTest, NameWaitAndPlaceAreSetAndWhatNoStopCanHaveIsRefused)
{
    Add();
    Add();
    ASSERT_EQ(Give("0.name", "top-floor"), PropertyEditResult::Applied);
    ASSERT_EQ(Give("0.wait", "0"), PropertyEditResult::Applied);
    ASSERT_EQ(Give("0.position", "0, 1, -7"), PropertyEditResult::Applied);
    const SplineStopList before = Stops();
    EXPECT_EQ(before[0], (SplineStop{ .Key = "top-floor", .Position = Vec3d(0, 1, -7) }));
    EXPECT_EQ(Give("1.name", "top-floor"), PropertyEditResult::Refused) << "taken";
    for (const std::string_view name : { "", "top floor" })
        EXPECT_EQ(Give("0.name", name), PropertyEditResult::Refused);
    for (const std::string_view wait : { "-1", "soon", "nan" })
        EXPECT_EQ(Give("0.wait", wait), PropertyEditResult::Refused);
    EXPECT_EQ(Give("0.position", "1e39, 0, 0"), PropertyEditResult::Refused);
    EXPECT_EQ(Give("5.name", "x"), PropertyEditResult::Gone);
    EXPECT_EQ(Stops(), before);

    ASSERT_EQ(Inspector.Act("SplineStops:stops.0", "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Stops().size(), 1u);
}

TEST_F(SplineStopsAuthoringTest, ADraggedStopSlidesAlongTheSplineAndAClickLeavesItWhereItWas)
{
    SetSplineStops(Entities(), Track, SplineStopList{ { .Key = "floor", .Position = Vec3d(1, 0, -3) } });
    const PointEditTarget handle = HandleOf("floor");
    {
        const auto click = handle.BeginEdit();
        click->Commit({ .Place = handle.World });
    }
    EXPECT_EQ(Stops()[0].Position, Vec3d(1, 0, -3));
    const auto drag = handle.BeginEdit();
    drag->Preview({ .Place = handle.World + Vec3d(4, 0, -2) });
    EXPECT_NEAR(Stops()[0].Position.Z, -5.0f, 1e-3f);
    drag->Cancel();
    EXPECT_EQ(Stops()[0].Position, Vec3d(1, 0, -3));
    HandleOf("floor").BeginEdit()->Commit({ .Place = handle.World + Vec3d(4, 0, -20) });
    EXPECT_NEAR((Stops()[0].Position - Vec3d(0, 0, -8)).Magnitude(), 0.0f, 1e-3f) << "no further than the end";
    Commands.Undo();
    EXPECT_EQ(Stops()[0].Position, Vec3d(1, 0, -3));
    HandleOf("floor").Remove();
    EXPECT_TRUE(Stops().empty());
}

TEST_F(SplineStopsAuthoringTest, StopsOnNoSplineOrInOnePlaceAreSaid)
{
    const auto isSaid = [&](std::string_view rule = "spline_stops.no_spline") {
        Workspace.World.Revalidate();
        return std::ranges::any_of(Workspace.World.ValidationRecords(),
                                   [&](const ContentRiskRecord& record) { return record.RuleId == rule; });
    };
    EXPECT_FALSE(isSaid());
    Add();
    EXPECT_FALSE(isSaid("spline_stops.one_place"));
    SetSplineStops(Entities(), Track, SplineStopList{ { .Key = "a", .Position = Vec3d(0, 0, 3) }, { .Key = "b", .Position = Vec3d(0, 0, 9) } });
    EXPECT_TRUE(isSaid("spline_stops.one_place")) << "both past the same end";
    Entities().RemoveComponent<Spline>(Track);
    EXPECT_TRUE(isSaid());
    EXPECT_TRUE(Shown().Points.empty());
    EXPECT_EQ(Inspector.Act("SplineStops:stops", "add", {}), PropertyEditResult::Applied) << "the spline may come after them";
}
