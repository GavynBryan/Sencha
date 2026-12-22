#include <graphics/vulkan/ScissorOver.h>

#include <gtest/gtest.h>

namespace
{
constexpr VkExtent2D kTarget{ 100, 50 };

void ExpectScissor(const Rect2d& region, std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height)
{
    const VkRect2D scissor = ScissorOver(region, kTarget);
    EXPECT_EQ(scissor.offset.x, x);
    EXPECT_EQ(scissor.offset.y, y);
    EXPECT_EQ(scissor.extent.width, width);
    EXPECT_EQ(scissor.extent.height, height);
}
}

TEST(ScissorOver, KeepsARegionInsideTheTarget)
{
    ExpectScissor(Rect2d{ 10.0f, 5.0f, 40.0f, 20.0f }, 10, 5, 40, 20);
    ExpectScissor(Rect2d{ 0.0f, 0.0f, 100.0f, 50.0f }, 0, 0, 100, 50);
}

TEST(ScissorOver, CutsARegionAtEveryEdgeOfTheTarget)
{
    ExpectScissor(Rect2d{ -10.0f, -5.0f, 40.0f, 20.0f }, 0, 0, 30, 15);
    ExpectScissor(Rect2d{ 90.0f, 40.0f, 40.0f, 20.0f }, 90, 40, 10, 10);
}

TEST(ScissorOver, IsEmptyForARegionOffTheTarget)
{
    ExpectScissor(Rect2d{ 200.0f, 10.0f, 40.0f, 20.0f }, 100, 10, 0, 20);
    ExpectScissor(Rect2d{ -80.0f, 10.0f, 40.0f, 20.0f }, 0, 10, 0, 20);
}
