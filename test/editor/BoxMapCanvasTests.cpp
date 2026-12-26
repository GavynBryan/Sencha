#include "map/BoxMapCanvas.h"

#include <SDL3/SDL_keycode.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// What a hand on a map asks for, and that nothing is asked for when it is interrupted.

namespace
{
constexpr Vec2d kA{ 0.0f, 0.0f };
constexpr Vec2d kB{ 400.0f, 200.0f };

BoxMap TwoBoxes()
{
    return { .Boxes = { { .Key = "a", .Title = "A", .Outlets = { { "next", "Next" } }, .StartsArrows = true, .At = kA },
                        { .Key = "b", .Title = "B", .At = kB } },
             .Arrows = { { .Key = "ab", .From = 0, .Outlet = 0, .To = 1, .Label = "when done" } } };
}

Rect2d PlateAt(const BoxMapCanvas& canvas, std::string_view title)
{
    const MapDrawing drawing = canvas.Draw();
    for (std::size_t i = 1; i < drawing.Plates.size(); ++i)
        if (drawing.Plates[i].Kind == MapMarkKind::Title && drawing.Plates[i].Text == title)
            return drawing.Plates[i - 1].At;
    ADD_FAILURE() << "no box " << title;
    return {};
}

class BoxMapCanvasTest : public ::testing::Test
{
protected:
    BoxMapCanvasTest() { Show(TwoBoxes()); }

    void Show(BoxMap map)
    {
        Map = std::move(map);
        Canvas.Show(Map, { .All = Ground, .Clear = Ground }, 1.0f);
    }

    // The window point of a map point, read off where a plate is drawn.
    [[nodiscard]] Vec2d InWindow(Vec2d onMap) const
    {
        const MapDrawing drawing = Canvas.Draw();
        const auto plate = std::ranges::find(drawing.Plates, MapMarkKind::Plate, &MapMark::Kind);
        const Rect2d first = LayOutBoxMap(Map).Boxes.front();
        return plate->At.Min() + (onMap - first.Min()) * (plate->At.Width() / first.Width());
    }

    void Press(Vec2d at, ModifierFlags modifiers = {}, MouseButton button = MouseButton::Left)
    {
        At = at;
        (void)Canvas.OnInput(PointerDownEvent{ .Position = at, .Button = button, .Modifiers = modifiers });
    }
    void MoveTo(Vec2d at)
    {
        const MapAsk asked = Canvas.OnInput(PointerMoveEvent{ .Position = at, .Delta = at - At, .Modifiers = {} }).Asked;
        EXPECT_TRUE(std::holds_alternative<std::monostate>(asked)) << "before it is let go";
        At = at;
    }
    MapAsk LetGo(MouseButton button = MouseButton::Left)
    {
        return Canvas.OnInput(PointerUpEvent{ .Position = At, .Button = button, .Modifiers = {} }).Asked;
    }
    MapAsk Drag(Vec2d from, Vec2d to)
    {
        Press(InWindow(from));
        const Vec2d end = InWindow(to);
        MoveTo(end);
        return LetGo();
    }
    MapAsk Click(Vec2d onMap, ModifierFlags modifiers = {})
    {
        Press(InWindow(onMap), modifiers);
        return LetGo();
    }

    [[nodiscard]] Vec2d OutletOfA() const { return MapOutletPoint(Map.Boxes[0], LayOutBoxMap(Map).Boxes[0], 0); }
    [[nodiscard]] Vec2d EndOfArrow() const { return LayOutBoxMap(Map).Arrows[0].back(); }

    Rect2d Ground{ 100.0f, 50.0f, 1000.0f, 700.0f };
    BoxMap Map;
    BoxMapCanvas Canvas;
    Vec2d At{};
};
} // namespace

TEST_F(BoxMapCanvasTest, TheFirstMapIsShownWholeAndLaterOnesAreSeenFromTheSamePlace)
{
    for (const MapMark& mark : Canvas.Draw().Plates)
    {
        EXPECT_TRUE(Ground.Contains(mark.At.Min()));
        EXPECT_TRUE(Ground.Contains(mark.At.Max()));
    }
    const Vec2d before = InWindow(kA);
    BoxMap more = TwoBoxes();
    more.Boxes.push_back({ .Key = "far", .Title = "Far", .At = Vec2d(5000.0f, 0.0f) });
    Show(std::move(more));
    EXPECT_EQ(InWindow(kA), before);
}

TEST_F(BoxMapCanvasTest, AMapTooWideToReadWholeIsFramedFromItsBeginning)
{
    BoxMap wide = TwoBoxes();
    for (int i = 0; i < 8; ++i)
        wide.Boxes.push_back({ .Key = std::to_string(i), .Title = "Later", .At = Vec2d(700.0f + 300.0f * static_cast<float>(i), 0.0f) });
    BoxMapCanvas canvas;
    canvas.Show(wide, { .All = Ground, .Clear = Ground }, 1.0f);
    const MapDrawing drawing = canvas.Draw();
    EXPECT_GE(drawing.Font, 8.99f);
    const auto first = std::ranges::find(drawing.Plates, MapMarkKind::Plate, &MapMark::Kind);
    ASSERT_NE(first, drawing.Plates.end());
    EXPECT_TRUE(Ground.Contains(first->At.Min()) && Ground.Contains(first->At.Max()));
    EXPECT_LT(first->At.Min().X, Ground.Min().X + 60.0f) << "and not from the middle";
}

TEST_F(BoxMapCanvasTest, AClickSelectsWhatIsUnderIt)
{
    const MapAsk box = Click(kB + Vec2d(60.0f, 20.0f));
    ASSERT_TRUE(std::holds_alternative<MapSelect>(box));
    EXPECT_EQ(std::get<MapSelect>(box).Boxes, std::vector<std::string>{ "b" });
    EXPECT_FALSE(std::get<MapSelect>(box).Toggles);

    const MapAsk toggled = Click(kA + Vec2d(60.0f, 20.0f), { .Ctrl = true });
    EXPECT_TRUE(std::get<MapSelect>(toggled).Toggles);

    const MapAsk nothing = Click(Vec2d(300.0f, -30.0f));
    ASSERT_TRUE(std::holds_alternative<MapSelect>(nothing));
    EXPECT_TRUE(std::get<MapSelect>(nothing).Boxes.empty());
}

TEST_F(BoxMapCanvasTest, ASecondClickOpensABoxOrAnArrow)
{
    (void)Click(kB + Vec2d(60.0f, 20.0f));
    const MapAsk opened = Click(kB + Vec2d(60.0f, 20.0f));
    ASSERT_TRUE(std::holds_alternative<MapOpen>(opened));
    EXPECT_EQ(std::get<MapOpen>(opened), (MapOpen{ .Key = "b" }));
    const Vec2d onLabel = LayOutBoxMap(Map).Labels[0].Center();
    (void)Click(onLabel);
    const MapAsk followed = Click(onLabel);
    ASSERT_TRUE(std::holds_alternative<MapOpen>(followed));
    EXPECT_EQ(std::get<MapOpen>(followed), (MapOpen{ .Key = "ab", .IsArrow = true }));
}

TEST_F(BoxMapCanvasTest, ASecondClickOnSomethingElseIsAFirstOne)
{
    const Vec2d inside = kB + Vec2d(1.0f, 20.0f);
    const Vec2d outside = kB + Vec2d(-1.0f, 20.0f);
    Map.Arrows.clear();
    Show(Map);
    (void)Click(outside);
    EXPECT_TRUE(std::holds_alternative<MapSelect>(Click(inside)));
    EXPECT_TRUE(std::holds_alternative<MapOpen>(Click(inside))) << "it was the first of these two";

    (void)Click(inside, { .Ctrl = true });
    EXPECT_TRUE(std::holds_alternative<MapSelect>(Click(inside)));

    Canvas.Cancel();
    EXPECT_TRUE(std::holds_alternative<MapSelect>(Click(inside))) << "another document may be shown by now";
}

TEST_F(BoxMapCanvasTest, ASecondClickThatAddsToTheSelectionTakesItBackAndOpensNothing)
{
    for (int click = 0; click < 2; ++click)
    {
        const MapAsk asked = Click(kB + Vec2d(60.0f, 20.0f), { .Ctrl = true });
        ASSERT_TRUE(std::holds_alternative<MapSelect>(asked));
        EXPECT_TRUE(std::get<MapSelect>(asked).Toggles);
    }
}

TEST_F(BoxMapCanvasTest, ADraggedBoxIsShownWhereItIsHeldAndAsksForItsPlaceOnce)
{
    const Rect2d a = PlateAt(Canvas, "A");
    Press(InWindow(kB + Vec2d(60.0f, 20.0f)));
    MoveTo(InWindow(kB + Vec2d(93.0f, 72.0f)));
    EXPECT_EQ(PlateAt(Canvas, "A"), a) << "the other stays";
    EXPECT_NEAR((PlateAt(Canvas, "B").Min() - InWindow(Vec2d(430.0f, 250.0f))).Magnitude(), 0.0f, 0.01f);
    const MapAsk asked = LetGo();
    ASSERT_TRUE(std::holds_alternative<MapMove>(asked));
    const std::vector<MapMove::Place>& places = std::get<MapMove>(asked).Places;
    ASSERT_EQ(places.size(), 1u);
    EXPECT_EQ(places[0].Box, "b");
    EXPECT_EQ(places[0].At, Vec2d(430.0f, 250.0f)) << "in steps of the grid";
}

TEST_F(BoxMapCanvasTest, SelectedBoxesMoveTogether)
{
    BoxMap map = TwoBoxes();
    map.Boxes[0].Selected = map.Boxes[1].Selected = true;
    Show(std::move(map));
    const MapAsk asked = Drag(kB + Vec2d(60.0f, 20.0f), kB + Vec2d(60.0f, 60.0f));
    ASSERT_TRUE(std::holds_alternative<MapMove>(asked));
    ASSERT_EQ(std::get<MapMove>(asked).Places.size(), 2u);
    EXPECT_EQ(std::get<MapMove>(asked).Places[0].At, kA + Vec2d(0.0f, 40.0f));
}

TEST_F(BoxMapCanvasTest, AnArrowIsDrawnFromAnOutletToABoxOrToTheGround)
{
    const MapAsk joined = Drag(OutletOfA(), kB + Vec2d(60.0f, 20.0f));
    ASSERT_TRUE(std::holds_alternative<MapConnect>(joined));
    EXPECT_EQ(std::get<MapConnect>(joined).From, "a");
    EXPECT_EQ(std::get<MapConnect>(joined).Outlet, "next");
    EXPECT_EQ(std::get<MapConnect>(joined).To, "b");

    const Vec2d itself = MapOutletPoint(Map.Boxes[0], LayOutBoxMap(Map).Boxes[0], std::nullopt);
    const MapAsk loose = Drag(itself, Vec2d(300.0f, 113.0f));
    ASSERT_TRUE(std::holds_alternative<MapConnect>(loose));
    EXPECT_FALSE(std::get<MapConnect>(loose).Outlet.has_value());
    EXPECT_FALSE(std::get<MapConnect>(loose).To.has_value());
    EXPECT_EQ(std::get<MapConnect>(loose).At, Vec2d(300.0f, 110.0f));
}

TEST_F(BoxMapCanvasTest, AnArrowsEndIsTakenElsewhereAndTheArrowIsNotDrawnTwiceMeanwhile)
{
    Press(InWindow(EndOfArrow()));
    MoveTo(InWindow(kA + Vec2d(60.0f, 20.0f)));
    EXPECT_EQ(Canvas.Draw().Lines.size(), 1u);
    const MapAsk asked = LetGo();
    ASSERT_TRUE(std::holds_alternative<MapReconnect>(asked));
    EXPECT_EQ(std::get<MapReconnect>(asked).Arrow, "ab");
    EXPECT_EQ(std::get<MapReconnect>(asked).To, "a");
}

TEST_F(BoxMapCanvasTest, AnArrowsEndLetGoWhereItWasAsksForNothing)
{
    EXPECT_TRUE(std::holds_alternative<std::monostate>(Drag(EndOfArrow(), EndOfArrow() - Vec2d(5.0f, 0.0f))));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(Drag(EndOfArrow(), kB + Vec2d(60.0f, 20.0f))));
    const Vec2d besideIt = EndOfArrow() - Vec2d(5.0f, 0.0f);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(Drag(besideIt, besideIt - Vec2d(5.0f, 0.0f))));
    const MapAsk taken = Drag(EndOfArrow(), EndOfArrow() - Vec2d(60.0f, 0.0f));
    ASSERT_TRUE(std::holds_alternative<MapReconnect>(taken));
    EXPECT_FALSE(std::get<MapReconnect>(taken).To.has_value());
}

TEST_F(BoxMapCanvasTest, AnOutletLetGoWhereItWasTakenAsksForNothing)
{
    for (const Vec2d& wobble : { Vec2d(5.0f, 0.0f), Vec2d(-5.0f, 0.0f), Vec2d(0.0f, 5.0f) })
        EXPECT_TRUE(std::holds_alternative<std::monostate>(Drag(OutletOfA(), OutletOfA() + wobble)));
    const MapAsk loop = Drag(OutletOfA(), OutletOfA() - Vec2d(40.0f, 0.0f));
    ASSERT_TRUE(std::holds_alternative<MapConnect>(loop));
    EXPECT_EQ(std::get<MapConnect>(loop).To, "a") << "dragged back over its own box on purpose";
}

TEST_F(BoxMapCanvasTest, ADragOverTheGroundSelectsWhatItTouches)
{
    const MapAsk asked = Drag(Vec2d(230.0f, -30.0f), Vec2d(410.0f, 215.0f));
    ASSERT_TRUE(std::holds_alternative<MapSelect>(asked));
    EXPECT_EQ(std::get<MapSelect>(asked).Boxes, std::vector<std::string>{ "b" });
}

TEST_F(BoxMapCanvasTest, WhateverCutsAGestureShortAsksForNothingAndPutsEverythingBack)
{
    const InputEvent interruptions[] = { KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} }, FocusLostEvent{} };
    const std::vector<Vec2d> starts = { kB + Vec2d(60.0f, 20.0f), OutletOfA(), EndOfArrow(), Vec2d(300.0f, -30.0f) };
    // Everything drawn: a loose arrow and a marquee are only that.
    const auto places = [&] {
        const MapDrawing drawing = Canvas.Draw();
        std::vector<Vec2d> at;
        for (const std::vector<MapMark>* marks : { &drawing.Plates, &drawing.Over })
            for (const MapMark& mark : *marks)
                at.push_back(mark.At.Min());
        for (const MapLine& line : drawing.Lines)
            at.insert(at.end(), line.Points.begin(), line.Points.end());
        return at;
    };
    const std::vector<Vec2d> before = places();
    for (const InputEvent& interruption : interruptions)
        for (const Vec2d start : starts)
        {
            Press(InWindow(start));
            MoveTo(At + Vec2d(60.0f, 60.0f));
            EXPECT_NE(places(), before);
            (void)Canvas.OnInput(interruption);
            EXPECT_EQ(places(), before);
            EXPECT_TRUE(std::holds_alternative<std::monostate>(LetGo()));
        }
}

TEST_F(BoxMapCanvasTest, CancelledByItsOwnerItShowsTheMapAsItWasGiven)
{
    const Vec2d inside = kB + Vec2d(60.0f, 20.0f);
    const auto places = [&] {
        std::vector<Rect2d> at;
        for (const MapMark& mark : Canvas.Draw().Plates)
            at.push_back(mark.At);
        return at;
    };
    const std::vector<Rect2d> before = places();
    Press(InWindow(inside));
    MoveTo(InWindow(inside + Vec2d(80.0f, 80.0f)));
    EXPECT_TRUE(Canvas.IsHeld());
    ASSERT_NE(places(), before);
    Canvas.Cancel();
    EXPECT_FALSE(Canvas.IsHeld());
    EXPECT_EQ(places(), before);
}

TEST_F(BoxMapCanvasTest, WhatIsAskedForIsBroughtIntoViewAndNothingMovesWhenItIsSeen)
{
    BoxMap map = TwoBoxes();
    map.Boxes.push_back({ .Key = "far", .Title = "Far", .At = Vec2d(5000.0f, 0.0f) });
    map.Arrows.push_back({ .Key = "far away", .From = 1, .To = 2, .Label = "later" });
    Show(std::move(map));
    const Vec2d before = InWindow(kA);
    Canvas.BringIntoView("b");
    Canvas.BringIntoView("missing");
    EXPECT_EQ(InWindow(kA), before);
    Canvas.BringIntoView("far");
    const std::vector<MapMark> plates = Canvas.Draw().Plates;
    const auto far = std::ranges::find(plates, "Far", &MapMark::Text);
    ASSERT_NE(far, plates.end());
    EXPECT_TRUE(Ground.Contains(far->At.Min()) && Ground.Contains(far->At.Max()));
    Canvas.BringIntoView("far away");
    EXPECT_EQ(std::ranges::count(Canvas.Draw().Over, "later", &MapMark::Text), 1);
}

TEST_F(BoxMapCanvasTest, ABoxIsLitOnlyWhileThePointerIsOverIt)
{
    const auto lit = [&] { return std::ranges::count(Canvas.Draw().Plates, true, &MapMark::Hot); };
    MoveTo(InWindow(kB + Vec2d(60.0f, 20.0f)));
    EXPECT_EQ(lit(), 1);
    MoveTo({ 20.0f, 20.0f });
    EXPECT_EQ(lit(), 0);
    MoveTo(InWindow(kB + Vec2d(60.0f, 20.0f)));
    ASSERT_EQ(lit(), 1);
    (void)Canvas.OnInput(FocusLostEvent{});
    EXPECT_EQ(lit(), 0);
}

TEST_F(BoxMapCanvasTest, AMapShownBeforeThereIsRoomIsFramedOnceThereIs)
{
    BoxMapCanvas canvas;
    canvas.Show(TwoBoxes(), {}, 1.0f);
    canvas.Show(TwoBoxes(), { .All = Ground, .Clear = Ground }, 1.0f);
    const std::vector<MapMark> plates = canvas.Draw().Plates;
    ASSERT_FALSE(plates.empty());
    EXPECT_EQ(plates.front().At, Canvas.Draw().Plates.front().At);
}

TEST_F(BoxMapCanvasTest, WhatIsFramedOrBroughtIntoViewIsClearOfWhatLiesOverTheMap)
{
    const Vec2d half(Ground.Width() * 0.5f, Ground.Height());
    const Rect2d left(Ground.Position, half);
    const Rect2d right(Ground.Position + Vec2d(half.X, 0.0f), half);
    BoxMapCanvas canvas;
    // Narrow enough for either half at a size it can be read.
    BoxMap map = TwoBoxes();
    map.Boxes[1].At = { 200.0f, 200.0f };
    const auto shown = [&](const Rect2d& clear) {
        canvas.Show(map, { .All = Ground, .Clear = clear }, 1.0f);
        return Rect2d::FromMinMax(PlateAt(canvas, "A").Min(), PlateAt(canvas, "B").Max());
    };
    EXPECT_TRUE(left.Contains(shown(left).Min()) && left.Contains(shown(left).Max()));
    EXPECT_TRUE(right.Contains(shown(right).Min()) && right.Contains(shown(right).Max())) << "it follows a card";

    const Vec2d middle = Ground.Center();
    (void)canvas.OnInput(PointerDownEvent{ .Position = middle, .Button = MouseButton::Middle, .Modifiers = {} });
    (void)canvas.OnInput(PointerMoveEvent{ .Position = middle + Vec2d(90.0f, 0.0f), .Delta = { 90.0f, 0.0f }, .Modifiers = {} });
    (void)canvas.OnInput(PointerUpEvent{ .Position = middle + Vec2d(90.0f, 0.0f), .Button = MouseButton::Middle, .Modifiers = {} });
    const Rect2d moved = shown(right);
    EXPECT_FALSE(right.Contains(moved.Max()));
    EXPECT_EQ(shown(left), moved) << "but not once the view was moved by hand";
    canvas.BringIntoView("b");
    EXPECT_TRUE(left.Contains(PlateAt(canvas, "B").Max()));
}

TEST_F(BoxMapCanvasTest, KeysReachOthersOnlyWhileNothingIsHeld)
{
    const KeyDownEvent undo{ .Key = SDLK_Z, .Modifiers = { .Ctrl = true } };
    EXPECT_EQ(Canvas.OnInput(undo).Consumed, InputConsumed::No);
    Press(InWindow(kB + Vec2d(60.0f, 20.0f)));
    EXPECT_EQ(Canvas.OnInput(undo).Consumed, InputConsumed::Yes);
}

TEST_F(BoxMapCanvasTest, TheWheelZoomsAboutThePointerAndTheOtherButtonsPan)
{
    const Vec2d corner = InWindow(kB);
    (void)Canvas.OnInput(WheelEvent{ .Position = corner, .Delta = -2.0f, .Modifiers = {} });
    EXPECT_NEAR((InWindow(kB) - corner).Magnitude(), 0.0f, 0.05f);
    EXPECT_LT((InWindow(kA) - corner).Magnitude(), (kA - kB).Magnitude());
    for (int i = 0; i < 40; ++i)
        (void)Canvas.OnInput(WheelEvent{ .Position = corner, .Delta = -1.0f, .Modifiers = {} });
    EXPECT_GT((InWindow(kA) - corner).Magnitude(), 50.0f) << "it stops before there is nothing to see";

    const Vec2d before = InWindow(kA);
    Press({ 600.0f, 600.0f }, {}, MouseButton::Middle);
    MoveTo({ 640.0f, 570.0f });
    EXPECT_TRUE(std::holds_alternative<std::monostate>(LetGo(MouseButton::Middle)));
    EXPECT_NEAR((InWindow(kA) - before - Vec2d(40.0f, -30.0f)).Magnitude(), 0.0f, 0.01f);
}

TEST_F(BoxMapCanvasTest, APressElsewhereInTheWindowIsNotTheMaps)
{
    const PointerDownEvent outside{ .Position = { 20.0f, 20.0f }, .Button = MouseButton::Left, .Modifiers = {} };
    EXPECT_EQ(Canvas.OnInput(outside).Consumed, InputConsumed::No);
    const PointerUpEvent letGo{ .Position = { 600.0f, 400.0f }, .Button = MouseButton::Left, .Modifiers = {} };
    EXPECT_EQ(Canvas.OnInput(letGo).Consumed, InputConsumed::No) << "whoever was pressed is waiting for it";
}

TEST_F(BoxMapCanvasTest, OnlyWhatIsOnTheGroundIsDrawnAndSmallTextIsLeftOut)
{
    BoxMap map = TwoBoxes();
    for (int i = 0; i < 200; ++i)
        map.Boxes.push_back({ .Key = std::to_string(i), .Title = "far",
                              .At = Vec2d(0.0f, 5000.0f + 100.0f * static_cast<float>(i)) });
    Show(std::move(map));
    EXPECT_LT(Canvas.Draw().Plates.size(), 20u);
    for (int i = 0; i < 40; ++i)
        (void)Canvas.OnInput(WheelEvent{ .Position = InWindow(kA), .Delta = -1.0f, .Modifiers = {} });
    for (const MapMark& mark : Canvas.Draw().Plates)
        EXPECT_EQ(mark.Kind, MapMarkKind::Plate) << mark.Text;
}

TEST_F(BoxMapCanvasTest, AFinerDisplayShowsTheSameAndLeavesOutTheSameText)
{
    const auto drawnSmall = [](float pixelScale) {
        const Rect2d ground(Vec2d(100.0f, 50.0f) * pixelScale, Vec2d(1000.0f, 700.0f) * pixelScale);
        BoxMapCanvas canvas;
        canvas.Show(TwoBoxes(), { .All = ground, .Clear = ground }, pixelScale);
        for (int i = 0; i < 40; ++i)
            (void)canvas.OnInput(WheelEvent{ .Position = ground.Center(), .Delta = -1.0f, .Modifiers = {} });
        return canvas.Draw();
    };
    for (const float pixelScale : { 1.0f, 2.0f, 3.0f })
    {
        const MapDrawing drawing = drawnSmall(pixelScale);
        EXPECT_EQ(drawing.Plates.size(), 2u) << "the plates alone, at " << pixelScale;
        ASSERT_EQ(drawing.Lines.size(), 1u);
        EXPECT_NEAR(drawing.Lines[0].Head, 0.35f, 0.01f) << "at " << pixelScale;
    }
}

TEST_F(BoxMapCanvasTest, AWindowTakenToAFinerDisplayShowsTheSamePartOfTheMap)
{
    (void)Canvas.OnInput(WheelEvent{ .Position = Ground.Center(), .Delta = -1.0f, .Modifiers = {} });
    const Rect2d before = PlateAt(Canvas, "B");
    const Rect2d finer(Ground.Min() * 2.0f, Ground.Size * 2.0f);
    Canvas.Show(Map, { .All = finer, .Clear = finer }, 2.0f);
    const Rect2d after = PlateAt(Canvas, "B");
    EXPECT_NEAR(after.Width(), before.Width() * 2.0f, 0.01f);
    EXPECT_NEAR((after.Min() - before.Min() * 2.0f).Magnitude(), 0.0f, 0.01f);
}

TEST_F(BoxMapCanvasTest, AHeadIsNoLongerThanTheEndOfALoop)
{
    BoxMap map = TwoBoxes();
    map.Arrows = { { .Key = "round", .From = 0, .Outlet = 0, .To = 0 }, { .Key = "over", .From = 1, .To = 1 } };
    Show(std::move(map));
    for (int i = 0; i < 40; ++i)
    {
        for (const MapLine& line : Canvas.Draw().Lines)
        {
            const float end = (line.Points.back() - line.Points[line.Points.size() - 2]).Magnitude();
            EXPECT_LE(line.Head * MapBoxMetrics::kHead, end + 0.01f);
        }
        (void)Canvas.OnInput(WheelEvent{ .Position = InWindow(kA), .Delta = -1.0f, .Modifiers = {} });
    }
}
