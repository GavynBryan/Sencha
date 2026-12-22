#include <graphics/vulkan/VulkanDescriptorCache.h>

#include <volk.h>

#include <graphics/vulkan/VulkanDeviceService.h>

namespace
{
    constexpr uint32_t kFrameUboBinding = 0;
    constexpr uint32_t kBindlessImageBinding = 0;

    bool PushConstantsEqual(const std::vector<VkPushConstantRange>& a,
                            const std::vector<VkPushConstantRange>& b)
    {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].stageFlags != b[i].stageFlags) return false;
            if (a[i].offset != b[i].offset) return false;
            if (a[i].size != b[i].size) return false;
        }
        return true;
    }
}

VulkanDescriptorCache::VulkanDescriptorCache(LoggingProvider& logging,
                                             VulkanDeviceService& device,
                                             VulkanBufferService& buffers,
                                             VulkanImageService& images)
    : Log(logging.GetLogger<VulkanDescriptorCache>())
    , Device(device.GetDevice())
    , Buffers(&buffers)
    , Images(&images)
{
    if (!device.IsValid() || !buffers.IsValid() || !images.IsValid())
    {
        Log.Error("Cannot create VulkanDescriptorCache: upstream services not valid");
        return;
    }

    if (!CreatePoolAndLayouts()) return;
    if (!AllocateSets()) return;

    Valid = true;
}

VulkanDescriptorCache::~VulkanDescriptorCache()
{
    for (auto& entry : PipelineLayouts)
    {
        if (entry.Layout != VK_NULL_HANDLE)
        {
            vkDestroyPipelineLayout(Device, entry.Layout, nullptr);
        }
    }
    PipelineLayouts.clear();

    if (BindlessSetLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(Device, BindlessSetLayout, nullptr);
        BindlessSetLayout = VK_NULL_HANDLE;
    }

    if (FrameSetLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(Device, FrameSetLayout, nullptr);
        FrameSetLayout = VK_NULL_HANDLE;
    }

    if (Pool != VK_NULL_HANDLE)
    {
        // Freeing the pool destroys every set allocated from it.
        vkDestroyDescriptorPool(Device, Pool, nullptr);
        Pool = VK_NULL_HANDLE;
    }
}

bool VulkanDescriptorCache::CreatePoolAndLayouts()
{
    VkDescriptorPoolSize poolSizes[2]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    poolSizes[0].descriptorCount = 1;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = kBindlessImageCapacity;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.maxSets = 2;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;

    if (vkCreateDescriptorPool(Device, &poolInfo, nullptr, &Pool) != VK_SUCCESS)
    {
        Log.Error("vkCreateDescriptorPool failed");
        return false;
    }

    // Set 0: frame UBO (dynamic). Kept in its own layout so it can stay a
    // dynamic UBO without tripping VUID-03001, which forbids dynamic UBO or
    // SSBO bindings from living alongside UPDATE_AFTER_BIND bindings.
    {
        VkDescriptorSetLayoutBinding binding{};
        binding.binding = kFrameUboBinding;
        binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.bindingCount = 1;
        layoutInfo.pBindings = &binding;

        if (vkCreateDescriptorSetLayout(Device, &layoutInfo, nullptr, &FrameSetLayout) != VK_SUCCESS)
        {
            Log.Error("vkCreateDescriptorSetLayout(frame) failed");
            return false;
        }
    }

    // Set 1: bindless sampled-image array. Partially-bound + update-after-bind
    // + variable-count so the set never needs rebuilding while game code
    // streams images in.
    {
        VkDescriptorSetLayoutBinding binding{};
        binding.binding = kBindlessImageBinding;
        binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        binding.descriptorCount = kBindlessImageCapacity;
        binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorBindingFlags bindingFlag =
            VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
            VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;

        VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{};
        flagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
        flagsInfo.bindingCount = 1;
        flagsInfo.pBindingFlags = &bindingFlag;

        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.pNext = &flagsInfo;
        layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        layoutInfo.bindingCount = 1;
        layoutInfo.pBindings = &binding;

        if (vkCreateDescriptorSetLayout(Device, &layoutInfo, nullptr, &BindlessSetLayout) != VK_SUCCESS)
        {
            Log.Error("vkCreateDescriptorSetLayout(bindless) failed");
            return false;
        }
    }

    return true;
}

bool VulkanDescriptorCache::AllocateSets()
{
    // Frame set: plain single-descriptor allocation.
    {
        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = Pool;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &FrameSetLayout;

        if (vkAllocateDescriptorSets(Device, &allocInfo, &FrameSet) != VK_SUCCESS)
        {
            Log.Error("vkAllocateDescriptorSets(frame) failed");
            return false;
        }
    }

    // Bindless set: variable-count tail allocated at full capacity so every
    // slot is addressable even though partially-bound leaves them empty.
    {
        const uint32_t variableCount = kBindlessImageCapacity;
        VkDescriptorSetVariableDescriptorCountAllocateInfo variableInfo{};
        variableInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
        variableInfo.descriptorSetCount = 1;
        variableInfo.pDescriptorCounts = &variableCount;

        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.pNext = &variableInfo;
        allocInfo.descriptorPool = Pool;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &BindlessSetLayout;

        if (vkAllocateDescriptorSets(Device, &allocInfo, &BindlessSet) != VK_SUCCESS)
        {
            Log.Error("vkAllocateDescriptorSets(bindless) failed");
            return false;
        }
    }

    return true;
}

VkPipelineLayout VulkanDescriptorCache::GetPipelineLayout(
    const std::vector<VkPushConstantRange>& pushConstants)
{
    if (!Valid) return VK_NULL_HANDLE;

    for (const auto& entry : PipelineLayouts)
    {
        if (PushConstantsEqual(entry.PushConstants, pushConstants))
        {
            return entry.Layout;
        }
    }

    const VkDescriptorSetLayout setLayouts[2] = { FrameSetLayout, BindlessSetLayout };

    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = 2;
    info.pSetLayouts = setLayouts;
    info.pushConstantRangeCount = static_cast<uint32_t>(pushConstants.size());
    info.pPushConstantRanges = pushConstants.data();

    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(Device, &info, nullptr, &layout) != VK_SUCCESS)
    {
        Log.Error("vkCreatePipelineLayout failed");
        return VK_NULL_HANDLE;
    }

    PipelineLayouts.push_back({ pushConstants, layout });
    return layout;
}

VkPipelineLayout VulkanDescriptorCache::GetDefaultPipelineLayout()
{
    static const std::vector<VkPushConstantRange> kNone;
    return GetPipelineLayout(kNone);
}

void VulkanDescriptorCache::SetFrameUniformBuffer(BufferHandle buffer)
{
    if (!Valid) return;

    if (Buffers->GetBuffer(buffer) == VK_NULL_HANDLE)
    {
        Log.Error("SetFrameUniformBuffer: invalid BufferHandle");
        return;
    }
    if (FrameUniformBuffer.IsValid() && !(FrameUniformBuffer == buffer))
    {
        // Binding 0 carries whichever buffer the widest declaration wrote, so a
        // second buffer here would silently leave passes reading the first.
        Log.Error("SetFrameUniformBuffer: the frame uniform buffer is already set; "
                  "one buffer serves binding 0 for the cache's life");
        return;
    }
    FrameUniformBuffer = buffer;
}

void VulkanDescriptorCache::RequireFrameUniformRange(VkDeviceSize requiredRange)
{
    if (!Valid) return;

    VkBuffer vkBuf = Buffers->GetBuffer(FrameUniformBuffer);
    if (vkBuf == VK_NULL_HANDLE)
    {
        Log.Error("RequireFrameUniformRange: no frame uniform buffer is set");
        return;
    }

    if (FrameUniformRangeExceedsBudget(requiredRange))
    {
        Log.Warn("RequireFrameUniformRange: {} bytes is past the {} byte frame UBO budget; "
                 "per-frame data this large belongs in a storage buffer",
                 static_cast<std::uint64_t>(requiredRange), kFrameUniformBudgetBytes);
    }

    const VkDeviceSize resolved = ResolveFrameUniformRange(FrameUniformRange, requiredRange);
    if (resolved == FrameUniformRange)
        return;
    FrameUniformRange = resolved;

    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = vkBuf;
    bufInfo.offset = 0;
    bufInfo.range = resolved;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = FrameSet;
    write.dstBinding = kFrameUboBinding;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    write.pBufferInfo = &bufInfo;

    vkUpdateDescriptorSets(Device, 1, &write, 0, nullptr);
}

BindlessImageIndex VulkanDescriptorCache::RegisterSampledImage(ImageHandle image, VkSampler sampler)
{
    if (!Valid) return {};

    if (Images->GetView(image) == VK_NULL_HANDLE)
    {
        Log.Error("RegisterSampledImage: invalid ImageHandle");
        return {};
    }
    if (sampler == VK_NULL_HANDLE)
    {
        Log.Error("RegisterSampledImage: null sampler");
        return {};
    }

    const BindlessKey key{ image, sampler };
    if (auto it = BindlessLookup.find(key); it != BindlessLookup.end())
    {
        return it->second;
    }

    uint32_t slot;
    if (const std::optional<uint32_t> recycled = BindlessRetired.TryPop(Retirement))
    {
        slot = *recycled;
    }
    else
    {
        if (BindlessNextSlot >= kBindlessImageCapacity)
        {
            Log.Error("Bindless image capacity ({}) exhausted ({} released slot(s) "
                      "still held for in-flight frames)",
                      kBindlessImageCapacity, BindlessRetired.PendingCount());
            return {};
        }
        slot = BindlessNextSlot++;
    }

    WriteBindlessSlot(slot, image, sampler);

    const BindlessImageIndex index{ slot };
    BindlessLookup.emplace(key, index);
    return index;
}

void VulkanDescriptorCache::UnregisterSampledImage(BindlessImageIndex index)
{
    if (!index.IsValid()) return;

    for (auto it = BindlessLookup.begin(); it != BindlessLookup.end(); ++it)
    {
        if (it->second == index)
        {
            // Stamped, not recycled: a frame already submitted can still
            // resolve this index when it executes.
            BindlessRetired.Push(index.Value, Retirement.Stamp());
            BindlessLookup.erase(it);
            return;
        }
    }
}

void VulkanDescriptorCache::UpdateSampledImage(BindlessImageIndex index, ImageHandle image, VkSampler sampler)
{
    if (!Valid || !index.IsValid()) return;

    if (Images->GetView(image) == VK_NULL_HANDLE)
    {
        Log.Error("UpdateSampledImage: invalid ImageHandle");
        return;
    }
    if (sampler == VK_NULL_HANDLE)
    {
        Log.Error("UpdateSampledImage: null sampler");
        return;
    }

    // Repoint the slot in place. Old image memory is retired separately by the
    // caller via the deletion queue; this only rewrites the descriptor.
    WriteBindlessSlot(index.Value, image, sampler);

    // Keep the dedup map consistent: drop whatever (old image, sampler) pair
    // pointed at this slot and record the new pairing, so a future
    // RegisterSampledImage can never alias a freed image onto this index.
    for (auto it = BindlessLookup.begin(); it != BindlessLookup.end(); ++it)
    {
        if (it->second == index)
        {
            BindlessLookup.erase(it);
            break;
        }
    }
    BindlessLookup.emplace(BindlessKey{ image, sampler }, index);
}

void VulkanDescriptorCache::WriteBindlessSlot(uint32_t slot, ImageHandle image, VkSampler sampler)
{
    VkDescriptorImageInfo imgInfo{};
    imgInfo.sampler = sampler;
    imgInfo.imageView = Images->GetSampledView(image);
    imgInfo.imageLayout = Images->GetSampledLayout(image);

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = BindlessSet;
    write.dstBinding = kBindlessImageBinding;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imgInfo;

    vkUpdateDescriptorSets(Device, 1, &write, 0, nullptr);
}
