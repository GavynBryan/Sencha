#include <gtest/gtest.h>

#include <graphics/vulkan/OnDemandPipelines.h>

TEST(OnDemandPipelines, BuildsEachKeyOnceAndTriesAgainAfterAFailure)
{
    int builds = 0;
    const auto answering = [&](VkPipeline pipeline) {
        return [&builds, pipeline] {
            ++builds;
            return pipeline;
        };
    };
    const auto first = reinterpret_cast<VkPipeline>(0x1000);
    const auto second = reinterpret_cast<VkPipeline>(0x2000);
    OnDemandPipelines<int> pipelines;
    EXPECT_EQ(pipelines.Ensure(1, answering(VK_NULL_HANDLE)), VK_NULL_HANDLE);
    EXPECT_EQ(pipelines.Ensure(1, answering(first)), first);
    EXPECT_EQ(pipelines.Ensure(2, answering(second)), second);
    EXPECT_EQ(builds, 3);
    EXPECT_EQ(pipelines.Ensure(1, answering(second)), first);
    EXPECT_EQ(builds, 3);
}
