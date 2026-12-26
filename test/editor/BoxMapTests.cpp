#include "map/ArrowRoute.h"
#include "map/BoxMapHit.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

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

TEST(BoxMapLayout, AnArrowsLabelLiesClearOfTheBoxesItJoins)
{
    BoxMap map{ .Boxes = { { .Key = "a", .Title = "A" }, { .Key = "b", .Title = "B" } },
                .Arrows = { { .Key = "there", .From = 0, .To = 1, .Label = std::string(60, 'w') },
                            { .Key = "back", .From = 1, .To = 0, .Label = std::string(60, 'w') } } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    for (const Rect2d& label : laid.Labels)
        for (const Rect2d& box : laid.Boxes)
            EXPECT_FALSE(label.Overlaps(box));
    const float labelled = laid.Boxes[1].Min().X;
    map.Arrows.front().Label = map.Arrows.back().Label = {};
    EXPECT_LT(LayOutBoxMap(map).Boxes[1].Min().X, labelled) << "with no labels they stand closer";
}

TEST(BoxMapLayout, TheLabelsOfArrowsBetweenTheSameBoxesNeverLieOnEachOther)
{
    const std::string several(50, 'w');
    for (const std::size_t to : { 1u, 0u })
        for (const Vec2d other : { Vec2d(500.0f, 0.0f), Vec2d(0.0f, 300.0f) })
        {
            const BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", other) },
                              .Arrows = { { .Key = "there", .From = 0, .To = to, .Label = several },
                                          { .Key = "back", .From = to, .To = 0, .Label = "short" },
                                          { .Key = "again", .From = 0, .To = to, .Label = several } } };
            const std::vector<Rect2d> labels = LayOutBoxMap(map).Labels;
            EXPECT_GT(labels[0].Height(), labels[1].Height()) << "a long one is written on several lines";
            for (const auto [one, next] : { std::pair(0u, 1u), std::pair(0u, 2u), std::pair(1u, 2u) })
                EXPECT_FALSE(labels[one].Overlaps(labels[next])) << one << " and " << next << " to " << to;
            for (const Rect2d& label : labels)
                EXPECT_TRUE(to == 1u || label.Center().Y < 0.0f) << "a loop's are over its box";
        }
}

TEST(BoxMapLayout, ALabelTooLongForItsRoomIsCutBetweenWords)
{
    EXPECT_EQ(MapLabelText("when it is over"), "when it is over");
    std::string words;
    for (int i = 0; i < 40; ++i)
        words += "word ";
    const std::string shown = MapLabelText(words);
    EXPECT_LT(shown.size(), words.size());
    EXPECT_TRUE(shown.ends_with("word\u2026")) << shown;
    std::string unbroken = "a";
    for (int i = 0; i < 100; ++i)
        unbroken += "\u00e9";
    const std::string cut = MapLabelText(unbroken);
    EXPECT_TRUE(cut.ends_with("\u00e9\u2026")) << "no letter is cut in two: " << cut;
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
    EXPECT_EQ(RouteBetweenBoxes(box, Rect2d(10.0f, 5.0f, 200.0f, 40.0f), 0.0f).size(), 2u);
    EXPECT_EQ(PointAlongRoute(std::vector{ Vec2d(0.0f, 0.0f), Vec2d(10.0f, 0.0f), Vec2d(10.0f, 10.0f) }, 0.75f),
              Vec2d(10.0f, 5.0f));
}

TEST(ArrowRoute, NoTwoArrowsBetweenTheSameBoxesLieOnEachOther)
{
    const Vec2d places[] = { Vec2d(400.0f, 0.0f), Vec2d(0.0f, 200.0f), Vec2d(0.0f, 0.0f) };
    for (const Vec2d other : places)
        for (const std::size_t to : { 0u, 1u })
        {
            BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", other) }, .Arrows = {} };
            for (std::size_t i = 0; i < 9; ++i)
                map.Arrows.push_back({ .Key = std::to_string(i), .From = i % 2 == 0 ? 0 : to, .To = i % 2 == 0 ? to : 0 });
            const LaidOutBoxMap laid = LayOutBoxMap(map);
            for (std::size_t i = 0; i < 9; ++i)
                for (std::size_t j = i + 1; j < 9; ++j)
                {
                    const float apart = (PointAlongRoute(laid.Arrows[i], 0.5f) - PointAlongRoute(laid.Arrows[j], 0.5f)).Magnitude();
                    EXPECT_GT(apart, 1.0f) << i << " and " << j << ", to " << to;
                }
        }
}

TEST(ArrowRoute, FromAnOutletBackToItsOwnBoxItGoesAround)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)) },
                .Arrows = { { .Key = "aa", .From = 0, .Outlet = 0, .To = 0 } } };
    map.Boxes[0].Outlets = { { "again", "Again" } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    EXPECT_EQ(laid.Arrows[0].back().X, laid.Boxes[0].Min().X);
    for (int i = 1; i < 20; ++i)
        EXPECT_FALSE(laid.Boxes[0].Contains(PointAlongRoute(laid.Arrows[0], static_cast<float>(i) / 20.0f))) << i;
}

TEST(BoxMapHit, WhereArrowsMeetTheSelectedOneIsFoundFirst)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(400.0f, 0.0f)) },
                .Arrows = { { .Key = "yes", .From = 0, .Outlet = 0, .To = 1 }, { .Key = "no", .From = 0, .Outlet = 1, .To = 1 } } };
    map.Boxes[0].Outlets = { { "yes", "Yes" }, { "no", "No" } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    const Vec2d meet = laid.Arrows[0].back();
    EXPECT_EQ(HitBoxMap(map, laid, meet, { .Near = 6.0f }), (MapHit{ MapPart::ArrowEnd, 1 }));
    map.Arrows[0].Selected = true;
    EXPECT_EQ(HitBoxMap(map, laid, meet, { .Near = 6.0f }), (MapHit{ MapPart::ArrowEnd, 0 }));
}

TEST(BoxMapHit, ALabelIsPartOfItsArrowWhileItIsDrawn)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(0.0f, 400.0f)) },
                .Arrows = { { .Key = "ab", .From = 0, .To = 1, .Label = "when the wave is over" } } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    const Vec2d inLabel = laid.Labels[0].Center() + Vec2d(40.0f, 0.0f);
    EXPECT_EQ(HitBoxMap(map, laid, inLabel, { .Near = 6.0f }), (MapHit{ MapPart::Arrow, 0 }));
    EXPECT_EQ(HitBoxMap(map, laid, inLabel, { .Near = 6.0f, .Labels = false }), MapHit{});
}

TEST(BoxMapHit, FindsTheThinPartsBeforeTheBoxesUnderThem)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(400.0f, 0.0f)),
                           Named("over", Vec2d(420.0f, 10.0f)) },
                .Arrows = { { .Key = "ab", .From = 0, .Outlet = 0, .To = 1 } } };
    map.Boxes[0].Outlets = { { "next", "Next" } };
    map.Boxes[0].StartsArrows = true;
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    const auto hit = [&](Vec2d at) { return HitBoxMap(map, laid, at, { .Near = 6.0f }); };
    const auto outlet = [&](std::optional<std::size_t> which) { return MapOutletPoint(map.Boxes[0], laid.Boxes[0], which); };
    EXPECT_EQ(hit(outlet(0) + Vec2d(3.0f, 0.0f)), (MapHit{ MapPart::Outlet, 0, 0 }));
    EXPECT_EQ(hit(outlet(std::nullopt)), (MapHit{ MapPart::Outlet, 0, std::nullopt }));
    EXPECT_EQ(hit(laid.Arrows[0].back()), (MapHit{ MapPart::ArrowEnd, 0 }));
    EXPECT_EQ(hit(PointAlongRoute(laid.Arrows[0], 0.5f) + Vec2d(0.0f, 3.0f)), (MapHit{ MapPart::Arrow, 0 }));
    EXPECT_EQ(hit(Vec2d(500.0f, 25.0f)), (MapHit{ MapPart::Box, 2 })) << "the later box is on top";
    EXPECT_EQ(hit(Vec2d(300.0f, 400.0f)), MapHit{});
}
