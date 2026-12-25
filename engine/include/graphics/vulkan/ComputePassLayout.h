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
    // What each binding of the set names, in order: all of them images, or all buffers.
    void WriteSet(VkDescriptorSet set, std::span<const VkDescriptorImageInfo> images) const;
    void WriteSet(VkDescriptorSet set, std::span<const VkDescriptorBufferInfo> buffers) const;

    // Null until Create has succeeded.
    [[nodiscard]] VkPipelineLayout GetPipelineLayout() const { return PipelineLayout; }

private:
    [[nodiscard]] VkWriteDescriptorSet WriteOf(VkDescriptorSet set, std::uint32_t binding) const;

    VkDevice Device = VK_NULL_HANDLE;
    std::vector<VkDescriptorType> Bindings;
    VkDescriptorSetLayout SetLayout = VK_NULL_HANDLE;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
};
