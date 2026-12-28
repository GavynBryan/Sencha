#include <math/geometry/2d/ConvexOutline.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
using Corners = std::vector<std::size_t>;
}

TEST(ConvexOutline, IsTheCornersAnticlockwiseFromTheLeftmost)
{
    const std::vector<Vec2d> points{ { 1.0f, 1.0f }, { 0.4f, 0.5f }, { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f } };
    EXPECT_EQ(ConvexOutlineOf(points), (Corners{ 4, 3, 0, 2 }));
}

TEST(ConvexOutline, LeavesOutWhatIsOnASideAndWhatIsThereTwice)
{
    const std::vector<Vec2d> points{ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 2.0f, 0.0f }, { 2.0f, 0.0f }, { 1.0f, 2.0f } };
    const Corners outline = ConvexOutlineOf(points);
    ASSERT_EQ(outline.size(), 3u);
    EXPECT_EQ(outline.front(), 0u);
    EXPECT_EQ(outline.back(), 4u);
}

TEST(ConvexOutline, OfALineIsItsEndsAndOfAPointThePoint)
{
    EXPECT_EQ(ConvexOutlineOf(std::vector<Vec2d>{ { 1.0f, 1.0f }, { 3.0f, 3.0f }, { 2.0f, 2.0f } }), (Corners{ 0, 1 }));
    EXPECT_EQ(ConvexOutlineOf(std::vector<Vec2d>{ { 1.0f, 1.0f }, { 1.0f, 1.0f } }).size(), 1u);
    EXPECT_TRUE(ConvexOutlineOf({}).empty());
}
