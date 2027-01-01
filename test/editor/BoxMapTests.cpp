#include "map/ArrowRoute.h"
#include "map/BoxMapHit.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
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
            for (const auto& [one, next] : { std::pair(0u, 1u), std::pair(0u, 2u), std::pair(1u, 2u) })
                EXPECT_FALSE(labels[one].Overlaps(labels[next])) << one << " and " << next << " to " << to;
            for (const Rect2d& label : labels)
                EXPECT_TRUE(to == 1u || label.Center().Y < 0.0f) << "a loop's are over its box";
        }
}

TEST(BoxMapLayout, LabelsWithNoClearPlaceStayStackedOnBoxesPutCloseTogether)
{
    for (const Vec2d other : { Vec2d(0.0f, 50.0f), Vec2d(210.0f, 0.0f), Vec2d(100.0f, 20.0f) })
        for (const char* label : { "timed out", "once nobody is left and every gate is open" })
        {
            const BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", other) },
                              .Arrows = { { .Key = "there", .From = 0, .To = 1, .Label = label },
                                          { .Key = "back", .From = 1, .To = 0, .Label = label } } };
            const std::vector<Rect2d> labels = LayOutBoxMap(map).Labels;
            EXPECT_FALSE(labels[0].Overlaps(labels[1])) << label << " at " << other.X << ", " << other.Y;
        }
}

TEST(BoxMapLayout, WhereABoxPutByHandCoversTheirCrossingEachArrowKeepsItsOwnLabel)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(640.0f, -160.0f)), Named("over", Vec2d(300.0f, -70.0f)) },
                .Arrows = { { .Key = "there", .From = 0, .Outlet = 0, .To = 1, .Label = "timed out" },
                            { .Key = "back", .From = 1, .Outlet = 0, .To = 0, .Label = "timed out" } } };
    for (MapBox& box : map.Boxes)
        box.Outlets = { { "next", "Next" } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    EXPECT_FALSE(laid.Labels[0].Overlaps(laid.Labels[1]));
    for (std::size_t i = 0; i < laid.Labels.size(); ++i)
    {
        EXPECT_FALSE(OverlapsAny(laid.Boxes, laid.Labels[i])) << i;
        EXPECT_LT(DistanceToRoute(laid.Arrows[i], laid.Labels[i].Center()), 1.0f) << i;
    }
}

TEST(BoxMapLayout, NoLabelLiesOnABoxHoweverItsArrowRuns)
{
    const auto labelled = [](std::vector<std::pair<std::size_t, std::size_t>> arrows, std::size_t boxes) {
        BoxMap map;
        for (std::size_t i = 0; i < boxes; ++i)
            map.Boxes.push_back(Named(std::to_string(i).c_str()));
        for (const auto& [from, to] : arrows)
            map.Arrows.push_back({ .Key = std::to_string(map.Arrows.size()), .From = from, .To = to,
                                   .Label = "when nobody is left and every gate is open again" });
        return map;
    };
    const std::pair<const char*, BoxMap> maps[] = {
        { "back over a chain", labelled({ { 0, 1 }, { 1, 2 }, { 2, 0 } }, 3) },
        { "back over a long chain", labelled({ { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 0 }, { 3, 0 }, { 4, 1 } }, 5) },
        { "both ways in one column", labelled({ { 0, 1 }, { 0, 2 }, { 1, 2 }, { 2, 1 } }, 3) },
        { "over another in one column", labelled({ { 0, 1 }, { 0, 2 }, { 0, 3 }, { 1, 3 }, { 3, 1 } }, 4) },
        { "from one group to another", labelled({ { 0, 1 }, { 2, 0 }, { 3, 1 } }, 4) },
        { "loops under another box", labelled({ { 0, 1 }, { 0, 2 }, { 2, 2 }, { 2, 2 } }, 3) },
    };
    for (const auto& [what, map] : maps)
    {
        const LaidOutBoxMap laid = LayOutBoxMap(map);
        for (std::size_t label = 0; label < laid.Labels.size(); ++label)
            for (std::size_t box = 0; box < laid.Boxes.size(); ++box)
                EXPECT_FALSE(laid.Labels[label].Overlaps(laid.Boxes[box])) << what << ": label " << label << " on box " << box;
    }
}

namespace
{
constexpr std::size_t kGraphBoxes = 4;
constexpr std::uint32_t kGraphs = 1u << (kGraphBoxes * (kGraphBoxes - 1));

// Each bit of `graph` is an arrow from one box to another, straight or `withOutlets` from an outlet beside it.
BoxMap GraphOf(std::uint32_t graph, bool withOutlets)
{
    BoxMap map;
    for (std::size_t i = 0; i < kGraphBoxes; ++i)
    {
        map.Boxes.push_back(Named(std::to_string(i).c_str()));
        if (withOutlets)
            map.Boxes.back().Outlets = { { "next", "Next" } };
    }
    std::uint32_t bit = 0;
    for (std::size_t from = 0; from < kGraphBoxes; ++from)
        for (std::size_t to = 0; to < kGraphBoxes; ++to)
        {
            if (from == to || ((graph >> bit++) & 1u) == 0)
                continue;
            map.Arrows.push_back({ .Key = std::to_string(bit), .From = from, .To = to, .Label = "once nobody is left" });
            if (withOutlets)
                map.Arrows.push_back({ .Key = std::to_string(bit) + "o", .From = from, .Outlet = 0, .To = to, .Label = "next" });
        }
    return map;
}

bool JoinTheSameBoxes(const MapArrow& one, const MapArrow& other)
{
    return std::minmax(one.From, one.To) == std::minmax(other.From, other.To);
}

// From wherever along the middle of the label is nearest, since it may lie beside its arrow.
float LabelToArrow(const Rect2d& label, std::span<const Vec2d> arrow)
{
    float nearest = DistanceToRoute(arrow, label.Center());
    for (const float across : { -0.4f, 0.4f })
        nearest = std::min(nearest, DistanceToRoute(arrow, label.Center() + Vec2d{ across * label.Width(), 0.0f }));
    return nearest;
}

void ExpectLabelsClearAndNearTheirArrows(const BoxMap& map, float mostAway)
{
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    for (std::size_t i = 0; i < laid.Labels.size(); ++i)
    {
        ASSERT_FALSE(OverlapsAny(laid.Boxes, laid.Labels[i])) << "label " << i;
        ASSERT_LE(LabelToArrow(laid.Labels[i], laid.Arrows[i]), mostAway) << "label " << i;
        for (std::size_t other = 0; other < i; ++other)
            ASSERT_FALSE(JoinTheSameBoxes(map.Arrows[i], map.Arrows[other]) && laid.Labels[i].Overlaps(laid.Labels[other]))
                << "labels " << other << " and " << i;
    }
}
} // namespace

TEST(BoxMapLayout, InAnyGraphOfFourBoxesLabelsLieNearTheirArrowsClearOfBoxesAndOfTheirPair)
{
    // Half a line of the label, and half the way to the other arrow of the two.
    for (std::uint32_t graph = 0; graph < kGraphs && !HasFatalFailure(); ++graph)
        ExpectLabelsClearAndNearTheirArrows(GraphOf(graph, false), 16.0f);
}

TEST(BoxMapLayout, InAnyGraphOfFourBoxesWithOutletsLabelsLieNearTheirArrowsClearOfBoxesAndOfTheirPair)
{
    // Half a stack of four labels, and the quarter of it that it may be slid by.
    for (std::uint32_t graph = 0; graph < kGraphs && !HasFatalFailure(); ++graph)
        ExpectLabelsClearAndNearTheirArrows(GraphOf(graph, true), 48.0f);
}

namespace
{
// Of `notes` lines under its title.
MapBox Listing(const char* key, std::size_t notes)
{
    MapBox box = Named(key);
    box.Width = 220.0f;
    box.Notes.assign(notes, { .Text = "something it does" });
    return box;
}

MapArrow Saying(std::size_t from, std::size_t to, const char* label)
{
    return { .Key = label, .From = from, .To = to, .Label = label };
}

constexpr const char* kJustSeen = "the time since it knew where its target was \u2264 3 s";
constexpr const char* kLost = "the time since it knew where its target was \u2265 6 s";
constexpr const char* kStuck = "with nothing possible, the time since it knew where its target was \u2265 4 s";
constexpr const char* kQuiet = "the seconds since it chose an attack or found its target \u2265 8 s";
constexpr const char* kCutOff = "not (it could walk to its target)";

void ExpectNoLabelOnAnother(const BoxMap& map)
{
    const std::vector<Rect2d> labels = LayOutBoxMap(map).Labels;
    for (std::size_t i = 0; i < labels.size(); ++i)
        for (std::size_t other = 0; other < i; ++other)
            EXPECT_FALSE(labels[i].Overlaps(labels[other])) << "labels " << other << " and " << i;
}
} // namespace

TEST(BoxMapLayout, AStackInTheWayOfAnotherIsSlidOverItsArrows)
{
    ExpectNoLabelOnAnother({ .Boxes = { Listing("hunt", 8), Listing("charge", 3), Listing("search", 2) },
                             .Arrows = { Saying(0, 2, kLost), Saying(0, 1, kQuiet), Saying(0, 2, kStuck), Saying(1, 2, kLost),
                                         Saying(1, 0, kQuiet), Saying(1, 2, kStuck), Saying(2, 0, kJustSeen) } });
}

TEST(BoxMapLayout, ALabelWithNoRoomOnItsArrowLiesBesideIt)
{
    ExpectNoLabelOnAnother(
        { .Boxes = { Listing("fight", 9), Listing("press", 4), Listing("climb", 5), Listing("chained", 5), Listing("search", 2) },
          .Arrows = { Saying(0, 2, kCutOff), Saying(0, 1, kQuiet), Saying(0, 1, kQuiet), Saying(0, 4, kLost),
                      Saying(1, 2, kCutOff), Saying(1, 0, kQuiet), Saying(1, 4, kLost), Saying(1, 4, kStuck),
                      Saying(2, 0, kCutOff), Saying(2, 4, kLost), Saying(2, 4, kStuck), Saying(3, 2, kCutOff),
                      Saying(3, 0, kCutOff), Saying(3, 1, kCutOff), Saying(3, 4, kStuck), Saying(4, 2, kStuck),
                      Saying(4, 0, kJustSeen), Saying(4, 1, kJustSeen) } });
}

TEST(BoxMapLayout, NoArrowOfAnyArrangementCrossesABoxBetweenWhereItCanGoAround)
{
    for (const Vec2d way : { Vec2d(400.0f, 0.0f), Vec2d(0.0f, 200.0f) })
    {
        const BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", way), Named("c", way * 2.0f) },
                          .Arrows = { { .Key = "ca", .From = 2, .To = 0 }, { .Key = "ac", .From = 0, .To = 2 },
                                      { .Key = "again", .From = 2, .To = 0 } } };
        const LaidOutBoxMap laid = LayOutBoxMap(map);
        for (std::size_t arrow = 0; arrow < map.Arrows.size(); ++arrow)
        {
            EXPECT_TRUE(OnEdgeOf(laid.Boxes[map.Arrows[arrow].From], laid.Arrows[arrow].front())) << arrow;
            EXPECT_TRUE(OnEdgeOf(laid.Boxes[map.Arrows[arrow].To], laid.Arrows[arrow].back())) << arrow;
            for (int i = 0; i <= 100; ++i)
                EXPECT_FALSE(laid.Boxes[1].Contains(PointAlongRoute(laid.Arrows[arrow], static_cast<float>(i) / 100.0f)))
                    << arrow << " at " << i;
        }
        for (const auto& [one, next] : { std::pair(0u, 1u), std::pair(0u, 2u), std::pair(1u, 2u) })
            EXPECT_GT((PointAlongRoute(laid.Arrows[one], 0.5f) - PointAlongRoute(laid.Arrows[next], 0.5f)).Magnitude(), 8.0f)
                << one << " and " << next << " run apart";
    }
}

TEST(BoxMapLayout, ArrowsThatGoAroundOnTwoSidesKeepTheirOwnLabels)
{
    for (const auto& [from, to] : { std::pair(2u, 0u), std::pair(0u, 2u) })
    {
        const BoxMap map{ .Boxes = { Named("a"), Named("b"), Named("c") },
                          .Arrows = { { .Key = "ab", .From = 0, .To = 1, .Label = "seen" },
                                      { .Key = "bc", .From = 1, .To = 2, .Label = "in reach" },
                                      { .Key = "lost", .From = 2, .To = 0, .Label = "lost the target" },
                                      { .Key = "late", .From = from, .To = to, .Label = "timed out" } } };
        const LaidOutBoxMap laid = LayOutBoxMap(map);
        ASSERT_GT(std::abs(laid.Arrows[2][1].Y - laid.Arrows[3][1].Y), 40.0f) << "one goes over and the other under";
        for (std::size_t i = 0; i < laid.Labels.size(); ++i)
            EXPECT_LT(DistanceToRoute(laid.Arrows[i], laid.Labels[i].Center()), 1.0f) << i;
    }
}

TEST(BoxMapLayout, AWayAroundGoesPastWhateverElseLiesOnIt)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(400.0f, 0.0f)), Named("c", Vec2d(1200.0f, 0.0f)),
                           Named("over", Vec2d(800.0f, -300.0f)), Named("under", Vec2d(800.0f, 45.0f)) },
                .Arrows = { { .Key = "ca", .From = 2, .To = 0 } } };
    map.Boxes[3].Notes.resize(17);
    map.Boxes[4].Notes.resize(17);
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    for (int i = 0; i <= 200; ++i)
        for (const std::size_t box : { 1u, 3u, 4u })
            EXPECT_FALSE(laid.Boxes[box].Contains(PointAlongRoute(laid.Arrows[0], static_cast<float>(i) / 200.0f))) << box;
}

TEST(BoxMapLayout, ALabelIsWrittenOnTheLinesItsRoomIsCountedBy)
{
    BoxMap map{ .Boxes = { Named("a"), Named("b") },
                .Arrows = { { .Key = "ab", .From = 0, .To = 1, .Label = "when it is over" } } };
    const LaidOutBoxMap one = LayOutBoxMap(map);
    EXPECT_EQ(one.LabelLines[0], std::vector<std::string>{ "when it is over" });
    map.Arrows[0].Label = "WHEN THE WAVE IS OVER AND NO WAVE IS LEFT TO COME";
    const LaidOutBoxMap several = LayOutBoxMap(map);
    EXPECT_GT(several.LabelLines[0].size(), 1u);
    EXPECT_EQ(several.Labels[0].Height(), one.Labels[0].Height() * static_cast<float>(several.LabelLines[0].size()));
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

TEST(BoxMapHit, ABoxIsTakenBeforeALabelThatHadNoClearPlace)
{
    BoxMap map{ .Boxes = { Named("a", Vec2d(0.0f, 0.0f)), Named("b", Vec2d(210.0f, 0.0f)) },
                .Arrows = { { .Key = "ab", .From = 0, .To = 1, .Label = "when the wave is over" } } };
    const LaidOutBoxMap laid = LayOutBoxMap(map);
    ASSERT_TRUE(laid.Labels[0].Overlaps(laid.Boxes[0]));
    EXPECT_EQ(HitBoxMap(map, laid, laid.Labels[0].Center() - Vec2d(40.0f, 0.0f), { .Near = 6.0f }), (MapHit{ MapPart::Box, 0 }));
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
