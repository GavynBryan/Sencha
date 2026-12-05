// The edits a view makes to a curve authored as keys over a unit span: a point
// maps to a place and a value and back, a press finds the key under it, and
// keys inserted, removed and dragged stay in order, apart and on the span.

#include "curves/KeyedCurve.h"

#include <gtest/gtest.h>

namespace
{
const CurveFrame kFrame{ .Region = Rect2d(100.0f, 50.0f, 200.0f, 100.0f), .Low = 0.0f, .High = 2.0f };
}

TEST(KeyedCurve, APointAndAKeyMapToEachOtherHeldToTheFrame)
{
    EXPECT_EQ(CurvePointOf(kFrame, 0.0f, 0.0f), Vec2d(100.0f, 150.0f)) << "the start at the bottom left";
    EXPECT_EQ(CurvePointOf(kFrame, 1.0f, 2.0f), Vec2d(300.0f, 50.0f)) << "the end at its highest at the top right";
    const CurveKey middle = CurveKeyAt(kFrame, Vec2d(200.0f, 100.0f));
    EXPECT_FLOAT_EQ(middle.At, 0.5f);
    EXPECT_FLOAT_EQ(middle.Value, 1.0f);
    const CurveKey outside = CurveKeyAt(kFrame, Vec2d(-50.0f, 900.0f));
    EXPECT_FLOAT_EQ(outside.At, 0.0f) << "a point off the frame is held to it";
    EXPECT_FLOAT_EQ(outside.Value, 0.0f);
}

TEST(KeyedCurve, APressFindsTheNearestKeyWithinItsRadius)
{
    const std::vector<CurveKey> keys = { { 0.0f, 0.0f }, { 0.5f, 1.0f }, { 0.52f, 1.0f }, { 1.0f, 2.0f } };
    EXPECT_EQ(CurveKeyNear(keys, kFrame, Vec2d(201.0f, 101.0f), 8.0f), std::optional<std::size_t>(1));
    EXPECT_EQ(CurveKeyNear(keys, kFrame, Vec2d(204.5f, 100.0f), 8.0f), std::optional<std::size_t>(2))
        << "the nearer of two close keys";
    EXPECT_FALSE(CurveKeyNear(keys, kFrame, Vec2d(250.0f, 140.0f), 8.0f));
    EXPECT_FALSE(CurveKeyNear({}, kFrame, Vec2d(100.0f, 150.0f), 8.0f));

    const std::vector<ColorStop> stops = { { 0.0f, Vec3d::One() }, { 0.75f, Vec3d::Zero() } };
    EXPECT_EQ(ColorStopNear(stops, kFrame, Vec2d(253.0f, 60.0f), 8.0f), std::optional<std::size_t>(1))
        << "a stop is found by where along the band it sits";
    EXPECT_FALSE(ColorStopNear(stops, kFrame, Vec2d(250.0f, 300.0f), 8.0f)) << "not from below the band";
}

TEST(KeyedCurve, AnInsertedKeyTakesItsPlaceInOrder)
{
    std::vector<CurveKey> keys = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
    EXPECT_EQ(InsertKey(keys, CurveKey{ 0.3f, 2.0f }, 16), std::optional<std::size_t>(1));
    EXPECT_EQ(InsertKey(keys, CurveKey{ 0.7f, 0.5f }, 16), std::optional<std::size_t>(2));
    ASSERT_EQ(keys.size(), 4u);
    for (std::size_t index = 1; index < keys.size(); ++index)
        EXPECT_LT(keys[index - 1].At, keys[index].At);
    EXPECT_FALSE(InsertKey(keys, CurveKey{ 0.3f + kCurveKeyGap * 0.5f, 1.0f }, 16)) << "never two at one place";
    EXPECT_FALSE(InsertKey(keys, CurveKey{ 1.5f, 1.0f }, 16)) << "never off the span";
    EXPECT_FALSE(InsertKey(keys, CurveKey{ 0.5f, 1.0f }, 4)) << "never past the capacity";
    EXPECT_EQ(keys.size(), 4u);
}

TEST(KeyedCurve, ACurveKeepsItsLastKey)
{
    std::vector<CurveKey> keys = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };
    EXPECT_FALSE(RemoveKey(keys, 2));
    EXPECT_TRUE(RemoveKey(keys, 0));
    ASSERT_EQ(keys.size(), 1u);
    EXPECT_FLOAT_EQ(keys[0].At, 1.0f);
    EXPECT_FALSE(RemoveKey(keys, 0));
}

TEST(KeyedCurve, ADraggedKeyStaysBetweenItsNeighboursAndOnTheSpan)
{
    struct Case
    {
        std::size_t Index;
        CurveKey Target;
        CurveKey Expected;
    };
    const Case cases[] = {
        { 1, { 0.9f, 1.5f }, { 0.6f - kCurveKeyGap, 1.5f } },
        { 1, { 0.1f, -3.0f }, { 0.2f + kCurveKeyGap, 0.0f } },
        { 1, { 0.4f, 9.0f }, { 0.4f, 2.0f } },
        { 0, { -1.0f, 1.0f }, { 0.0f, 1.0f } },
        { 3, { 2.0f, 1.0f }, { 1.0f, 1.0f } },
        { 3, { 0.1f, 1.0f }, { 0.6f + kCurveKeyGap, 1.0f } },
    };
    for (const Case& test : cases)
    {
        std::vector<CurveKey> keys = { { 0.2f, 1.0f }, { 0.4f, 1.0f }, { 0.6f, 1.0f }, { 0.8f, 1.0f } };
        if (test.Index == 0)
            keys[0].At = 0.1f;
        MoveCurveKey(keys, test.Index, test.Target, kFrame.Low, kFrame.High);
        EXPECT_NEAR(keys[test.Index].At, test.Expected.At, 1e-6f) << "key " << test.Index;
        EXPECT_FLOAT_EQ(keys[test.Index].Value, test.Expected.Value) << "key " << test.Index;
        for (std::size_t index = 1; index < keys.size(); ++index)
            EXPECT_LT(keys[index - 1].At, keys[index].At) << "order kept";
    }
    std::vector<ColorStop> stops = { { 0.0f, Vec3d::One() }, { 0.5f, Vec3d::Zero() } };
    MoveKey(stops, 1, 1.4f);
    EXPECT_FLOAT_EQ(stops[1].At, 1.0f) << "a stop moves the same way";
}

TEST(KeyedCurve, LanesStackDownTheirAreaTheSameHeightEach)
{
    const std::vector<Rect2d> regions = StackCurveRegions(Rect2d(10.0f, 20.0f, 300.0f, 212.0f), 3, 6.0f);
    ASSERT_EQ(regions.size(), 3u);
    for (const Rect2d& region : regions)
    {
        EXPECT_FLOAT_EQ(region.Height(), 66.6666667f);
        EXPECT_FLOAT_EQ(region.Width(), 300.0f);
    }
    EXPECT_FLOAT_EQ(regions[2].Max().Y, 232.0f) << "the last ends where the area does";
    EXPECT_TRUE(StackCurveRegions(Rect2d(0.0f, 0.0f, 10.0f, 10.0f), 0, 6.0f).empty());
}
