// The one polygon clip works on any corner that says where it is and how two of them meet.

#include <math/geometry/3d/ConvexPolygonClip.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
struct ShadedCorner
{
    float Across = 0.0f;
    float Up = 0.0f;
    float Shade = 0.0f;
};

const std::vector<ShadedCorner> kSquare{ { 0, 0, 0 }, { 4, 0, 8 }, { 4, 4, 8 }, { 0, 4, 0 } };

ShadedCorner Between(const ShadedCorner& from, const ShadedCorner& to, float fromDistance, float toDistance)
{
    const float along = fromDistance / (fromDistance - toDistance);
    return { from.Across + (to.Across - from.Across) * along, from.Up + (to.Up - from.Up) * along,
             from.Shade + (to.Shade - from.Shade) * along };
}

auto LeftOf(float line)
{
    return [line](const ShadedCorner& corner) { return line - corner.Across; };
}
} // namespace

TEST(ConvexPolygonClip, ACutCarriesWhateverItsCornersCarry)
{
    std::vector<ShadedCorner> kept;
    ClipConvexPolygonInto(kSquare, LeftOf(1.0f), Between, kept);
    ASSERT_EQ(kept.size(), 4u);
    for (const ShadedCorner& corner : kept)
        EXPECT_FLOAT_EQ(corner.Shade, 2.0f * corner.Across);
    EXPECT_FLOAT_EQ(kept[1].Across, 1.0f);
    EXPECT_FLOAT_EQ(kept[2].Up, 4.0f) << "in the polygon's own winding";
}

TEST(ConvexPolygonClip, WithoutSliversACornerNearTheBoundaryIsOnIt)
{
    constexpr float near = 0.01f;
    std::vector<ShadedCorner> kept;

    ClipConvexPolygonWithoutSliversInto(kSquare, LeftOf(3.995f), near, Between, kept);
    ASSERT_EQ(kept.size(), 4u);
    EXPECT_EQ(kept[1].Across, 4.0f) << "kept as it is, not trimmed by a hair";

    ClipConvexPolygonWithoutSliversInto(kSquare, LeftOf(0.005f), near, Between, kept);
    EXPECT_TRUE(kept.empty()) << "a strip thinner than the tolerance";

    ClipConvexPolygonWithoutSliversInto(kSquare, LeftOf(0.02f), near, Between, kept);
    EXPECT_EQ(kept.size(), 4u);
}

TEST(ConvexPolygonClip, OnlyTheClipWithoutSliversDropsWhatLiesOnTheBoundary)
{
    std::vector<ShadedCorner> kept;
    ClipConvexPolygonInto(kSquare, LeftOf(0.0f), Between, kept);
    EXPECT_EQ(kept.size(), 2u);
    ClipConvexPolygonWithoutSliversInto(kSquare, LeftOf(0.0f), 0.0f, Between, kept);
    EXPECT_TRUE(kept.empty());
}

TEST(ConvexPolygonClip, AFanFillsThePolygonFromItsFirstCorner)
{
    std::vector<std::size_t> corners;
    ForEachFanCorner(5, [&](std::size_t corner) { corners.push_back(corner); });
    EXPECT_EQ(corners, (std::vector<std::size_t>{ 0, 1, 2, 0, 2, 3, 0, 3, 4 }));
    corners.clear();
    ForEachFanCorner(2, [&](std::size_t corner) { corners.push_back(corner); });
    EXPECT_TRUE(corners.empty());
}
