#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

// How the shader of a compute pass takes its input: one descriptor set, whose binding i is the i-th kind given
// to Create, and one block of push constants.
class ComputePassLayout
{
public:
    // Makes both or neither.
    [[nodiscard]] bool Create(VkDevice device, std::span<const VkDescriptorType> bindings, std::uint32_t pushBytes);
    void Destroy();

    // The caller destroys the pool. Null when it could not be made.
    [[nodiscard]] VkDescriptorPool CreatePool(std::uint32_t sets) const;
    // Null when the pool has none left.
    [[nodiscard]] VkDescriptorSet AllocateSet(VkDescriptorPool pool) const;

    // Null until Create has succeeded.
    [[nodiscard]] VkPipelineLayout GetPipelineLayout() const { return PipelineLayout; }

private:
    VkDevice Device = VK_NULL_HANDLE;
    std::vector<VkDescriptorType> Bindings;
    VkDescriptorSetLayout SetLayout = VK_NULL_HANDLE;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
};
