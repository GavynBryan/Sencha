#include <graphics/vulkan/ImmediatePipeline.h>

#include <gtest/gtest.h>

// What a short scratch may cut a submission into: never half a line or half a triangle.
TEST(ImmediatePipeline, WhatIsDrawnAloneIsAWholePrimitive)
{
    constexpr std::uint32_t submitted = 12;
    const auto elements = [](VkPrimitiveTopology topology, std::uint32_t expansion = 0) {
        return ElementsPerPrimitive({ .Topology = topology, .InstanceExpansion = expansion }, submitted);
    };
    EXPECT_EQ(elements(VK_PRIMITIVE_TOPOLOGY_LINE_LIST), 2u);
    EXPECT_EQ(elements(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST), 3u);
    EXPECT_EQ(elements(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 6), 1u) << "each record is a whole wide line";
    EXPECT_EQ(elements(VK_PRIMITIVE_TOPOLOGY_LINE_STRIP), submitted) << "a strip is drawn whole or not at all";
}
