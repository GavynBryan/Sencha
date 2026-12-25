#include "map/ArrowRoute.h"
#include "map/BoxMapHit.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

// Where boxes go, where arrows run between them, and what is under a point.

namespace
{
MapBox Named(const char* key, std::optional<Vec2d> at = {})
{
    return { .Key = key, .Title = key, .At = at };
}

BoxMap Branching()
{
    return { .Boxes = { Named("a"), Named("b"), Named("c"), Named("d"), Named("alone") },
             .Arrows = { { .Key = "ab", .From = 0, .To = 1 },
                         { .Key = "ac", .From = 0, .To = 2 },
                         { .Key = "bd", .From = 1, .To = 3 },
                         { .Key = "da", .From = 3, .To = 0 } } };
}

bool OnEdgeOf(const Rect2d& box, Vec2d point)
{
    const float off = std::min({ std::abs(point.X - box.Min().X), std::abs(point.X - box.Max().X),
                                 std::abs(point.Y - box.Min().Y), std::abs(point.Y - box.Max().Y) });
    return off < 0.01f;
}
} // namespace

TEST(BoxMapLayout, ABoxIsAColumnAfterTheOneThatLeadsToItAndNoneLieOnEachOther)
{
    const LaidOutBoxMap laid = LayOutBoxMap(Branching());
    EXPECT_EQ(laid.Boxes[0].Min(), Vec2d(0.0f, 0.0f));
    EXPECT_GT(laid.Boxes[1].Min().X, laid.Boxes[0].Max().X);
    EXPECT_EQ(laid.Boxes[2].Min().X, laid.Boxes[1].Min().X);
    EXPECT_GT(laid.Boxes[3].Min().X, laid.Boxes[1].Max().X);
    EXPECT_GT(laid.Boxes[4].Min().Y, laid.Boxes[2].Max().Y) << "what nothing leads to is below";
    for (std::size_t i = 0; i < laid.Boxes.size(); ++i)
        for (std::size_t other = i + 1; other < laid.Boxes.size(); ++other)
            EXPECT_FALSE(laid.Boxes[i].Overlaps(laid.Boxes[other])) << i << " and " << other;
}

TEST(BoxMapLayout, PuttingOneBoxMovesNoOther)
{
    const LaidOutBoxMap before = LayOutBoxMap(Branching());
    BoxMap map = Branching();
    map.Boxes[1].At = Vec2d(700.0f, -300.0f);
    const LaidOutBoxMap after = LayOutBoxMap(map);
    EXPECT_EQ(after.Boxes[1].Min(), Vec2d(700.0f, -300.0f));
    for (const std::size_t box : { 0u, 2u, 3u, 4u })
        EXPECT_EQ(after.Boxes[box], before.Boxes[box]) << box;
}

TEST(BoxMapLayout, ABoxHasRoomForItsNotesAndOutletsAndEachOutletItsOwnPlace)
{
    BoxMap map{ .Boxes = { Named("a"), Named("b") }, .Arrows = {} };
    map.Boxes[1].Notes = { { "one" }, { "two" } };
    map.Boxes[1].Outlets = { { "yes", "Yes" }, { "no", "No" } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    EXPECT_GT(laid.Boxes[1].Height(), laid.Boxes[0].Height());
    const Vec2d yes = MapOutletPoint(map.Boxes[1], laid.Boxes[1], 0);
    const Vec2d no = MapOutletPoint(map.Boxes[1], laid.Boxes[1], 1);
    EXPECT_EQ(yes.X, laid.Boxes[1].Max().X);
    EXPECT_LT(yes.Y, no.Y);
    EXPECT_LT(no.Y, laid.Boxes[1].Max().Y);
}

TEST(ArrowRoute, RunsFromEdgeToEdgeAndTwoBetweenTheSameBoxesRunSideBySide)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(400.0f, 200.0f)) },
                .Arrows = { { .Key = "there", .From = 0, .To = 1 }, { .Key = "back", .From = 1, .To = 0 } } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    for (std::size_t i = 0; i < 2; ++i)
    {
        EXPECT_TRUE(OnEdgeOf(laid.Boxes[map.Arrows[i].From], laid.Arrows[i].front())) << i;
        EXPECT_TRUE(OnEdgeOf(laid.Boxes[map.Arrows[i].To], laid.Arrows[i].back())) << i;
    }
    EXPECT_GT((laid.Arrows[0].front() - laid.Arrows[1].back()).Magnitude(), 8.0f) << "there and back are two lines";
}

TEST(ArrowRoute, FromAnOutletItEndsAtTheLeftOfTheOther)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(-500.0f, 300.0f)) },
                .Arrows = { { .Key = "ab", .From = 0, .Outlet = 0, .To = 1 } } };
    map.Boxes[0].Outlets = { { "next", "" } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    EXPECT_EQ(laid.Arrows[0].front(), MapOutletPoint(map.Boxes[0], laid.Boxes[0], 0));
    EXPECT_EQ(laid.Arrows[0].back().X, laid.Boxes[1].Min().X);
    EXPECT_GT(laid.Arrows[0][1].X, laid.Arrows[0][0].X) << "it leaves to the right even when the other is to the left";
}

TEST(ArrowRoute, ABoxThatLeadsToItselfHasALoopAndBoxesOnEachOtherStillHaveALine)
{
    const Rect2d box(0.0f, 0.0f, 200.0f, 40.0f);
    const std::vector<Vec2d> loop = RouteBackToBox(box, 0.0f);
    EXPECT_TRUE(OnEdgeOf(box, loop.front()));
    EXPECT_TRUE(OnEdgeOf(box, loop.back()));
    EXPECT_NE(loop.front(), loop.back());
    EXPECT_GE(RouteBetweenBoxes(box, box, 0.0f).size(), 2u);
    EXPECT_EQ(RouteBetweenBoxes(box, Rect2d(10.0f, 5.0f, 200.0f, 40.0f), 0.0f).size(), 2u);
    EXPECT_EQ(PointAlongRoute(std::vector{ Vec2d(0.0f, 0.0f), Vec2d(10.0f, 0.0f), Vec2d(10.0f, 10.0f) }, 0.75f),
              Vec2d(10.0f, 5.0f));
}

TEST(BoxMapHit, FindsTheThinPartsBeforeTheBoxesUnderThem)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(400.0f, 0.0f)),
                           Named("over", Vec2d(420.0f, 10.0f)) },
                .Arrows = { { .Key = "ab", .From = 0, .Outlet = 0, .To = 1 } } };
    map.Boxes[0].Outlets = { { "next", "Next" } };
    map.Boxes[0].StartsArrows = true;
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    const auto hit = [&](Vec2d at) { return HitBoxMap(map, laid, at, 6.0f); };
    const auto outlet = [&](std::optional<std::size_t> which) { return MapOutletPoint(map.Boxes[0], laid.Boxes[0], which); };
    EXPECT_EQ(hit(outlet(0) + Vec2d(3.0f, 0.0f)), (MapHit{ MapPart::Outlet, 0, 0 }));
    EXPECT_EQ(hit(outlet(std::nullopt)), (MapHit{ MapPart::Outlet, 0, std::nullopt }));
    EXPECT_EQ(hit(laid.Arrows[0].back()), (MapHit{ MapPart::ArrowEnd, 0 }));
    EXPECT_EQ(hit(PointAlongRoute(laid.Arrows[0], 0.5f) + Vec2d(0.0f, 3.0f)), (MapHit{ MapPart::Arrow, 0 }));
    EXPECT_EQ(hit(Vec2d(500.0f, 25.0f)), (MapHit{ MapPart::Box, 2 })) << "the later box is on top";
    EXPECT_EQ(hit(Vec2d(300.0f, 400.0f)), MapHit{});
}
