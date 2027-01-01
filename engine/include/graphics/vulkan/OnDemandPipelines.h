#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <utility>
#include <vector>

// Pipelines built one at a time, each when its key is first asked for. For what few of the variants it could have are
// ever drawn with, as a material's own shader; PipelineVariantSet builds a whole family at once instead.
template <typename Key>
class OnDemandPipelines
{
public:
    // The key's pipeline, from `build()` the first time. VK_NULL_HANDLE when that fails, and the next call tries again.
    template <typename BuildFn>
    [[nodiscard]] VkPipeline Ensure(const Key& key, BuildFn&& build)
    {
        const auto built = std::ranges::find(Built, key, &std::pair<Key, VkPipeline>::first);
        if (built != Built.end())
            return built->second;
        const VkPipeline pipeline = build();
        if (pipeline != VK_NULL_HANDLE)
            Built.emplace_back(key, pipeline);
        return pipeline;
    }

private:
    std::vector<std::pair<Key, VkPipeline>> Built;
};
