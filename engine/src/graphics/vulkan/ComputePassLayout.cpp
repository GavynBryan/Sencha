#include <graphics/vulkan/ComputePassLayout.h>

#include <volk.h>

#include <graphics/vulkan/PushConstantLimit.h>

#include <cassert>

bool ComputePassLayout::Create(VkDevice device, std::span<const VkDescriptorType> bindings, std::uint32_t pushBytes)
{
    assert(PipelineLayout == VK_NULL_HANDLE && "Created once until it is destroyed");
    assert(pushBytes > 0 && pushBytes <= kGuaranteedPushConstantBytes);
    Device = device;
    Bindings.assign(bindings.begin(), bindings.end());

    std::vector<VkDescriptorSetLayoutBinding> described;
    for (const VkDescriptorType kind : Bindings)
        described.push_back({ .binding = static_cast<std::uint32_t>(described.size()),
                              .descriptorType = kind,
                              .descriptorCount = 1,
                              .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                              .pImmutableSamplers = nullptr });
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = static_cast<std::uint32_t>(described.size());
    setInfo.pBindings = described.data();
    if (vkCreateDescriptorSetLayout(Device, &setInfo, nullptr, &SetLayout) != VK_SUCCESS)
        return false;

    const VkPushConstantRange push{ VK_SHADER_STAGE_COMPUTE_BIT, 0, pushBytes };
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = 1;
    info.pSetLayouts = &SetLayout;
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(Device, &info, nullptr, &PipelineLayout) == VK_SUCCESS)
        return true;
    Destroy();
    return false;
}

void ComputePassLayout::Destroy()
{
    if (PipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    if (SetLayout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(Device, SetLayout, nullptr);
    *this = {};
}

VkDescriptorPool ComputePassLayout::CreatePool(std::uint32_t sets) const
{
    std::vector<VkDescriptorPoolSize> sizes;
    for (const VkDescriptorType kind : Bindings)
        sizes.push_back({ kind, sets });
    VkDescriptorPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.maxSets = sets;
    info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    info.pPoolSizes = sizes.data();
    VkDescriptorPool pool = VK_NULL_HANDLE;
    return vkCreateDescriptorPool(Device, &info, nullptr, &pool) == VK_SUCCESS ? pool : VK_NULL_HANDLE;
}

VkDescriptorSet ComputePassLayout::AllocateSet(VkDescriptorPool pool) const
{
    VkDescriptorSetAllocateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    info.descriptorPool = pool;
    info.descriptorSetCount = 1;
    info.pSetLayouts = &SetLayout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    return vkAllocateDescriptorSets(Device, &info, &set) == VK_SUCCESS ? set : VK_NULL_HANDLE;
}

VkWriteDescriptorSet ComputePassLayout::WriteOf(VkDescriptorSet set, std::uint32_t binding) const
{
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = Bindings[binding];
    return write;
}

void ComputePassLayout::WriteSet(VkDescriptorSet set, std::span<const VkDescriptorImageInfo> images) const
{
    assert(images.size() == Bindings.size());
    for (std::uint32_t binding = 0; binding < images.size(); ++binding)
    {
        VkWriteDescriptorSet write = WriteOf(set, binding);
        write.pImageInfo = &images[binding];
        vkUpdateDescriptorSets(Device, 1, &write, 0, nullptr);
    }
}

void ComputePassLayout::WriteSet(VkDescriptorSet set, std::span<const VkDescriptorBufferInfo> buffers) const
{
    assert(buffers.size() == Bindings.size());
    for (std::uint32_t binding = 0; binding < buffers.size(); ++binding)
    {
        VkWriteDescriptorSet write = WriteOf(set, binding);
        write.pBufferInfo = &buffers[binding];
        vkUpdateDescriptorSets(Device, 1, &write, 0, nullptr);
    }
}
