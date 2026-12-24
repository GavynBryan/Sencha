#include <render/pass/LightBindings.h>

#include <volk.h>

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <graphics/vulkan/VulkanUploadContextService.h>

namespace
{
    // Mirrored by shadow_sampling.glsli, probe_sampling.glsli and reflection_sampling.glsli.
    constexpr std::uint32_t kSpotShadowAtlasBinding = 0;
    constexpr std::uint32_t kPointShadowCubesBinding = 1;
    constexpr std::uint32_t kProbeVolumesBinding = 2;
    constexpr std::uint32_t kReflectionCubesBinding = 3;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    // The shadow maps again without the comparison, for the debug views alone.
    constexpr std::uint32_t kRawSpotShadowAtlasBinding = 4;
    constexpr std::uint32_t kRawPointShadowCubesBinding = 5;
#endif

    VkDescriptorSetLayoutBinding SampledImages(std::uint32_t binding, std::uint32_t count)
    {
        return { .binding = binding,
                 .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 .descriptorCount = count,
                 .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                 .pImmutableSamplers = nullptr };
    }

    VkSamplerCreateInfo MakeClampedLinearSampler()
    {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = VK_FILTER_LINEAR;
        info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.minLod = 0.0f;
        info.maxLod = 0.0f;
        return info;
    }
}

bool LightBindings::Setup(const RendererServices& services)
{
    Images = services.Images;
    Upload = services.Upload;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    if (Images == nullptr || Device == VK_NULL_HANDLE || Upload == nullptr || services.Samplers == nullptr)
        return false;
    ReflectionSampler = services.Samplers->GetLinearClamp();

    if (!CreateSamplers() || !CreateDummies() || !CreateSetObjects())
    {
        Teardown();
        return false;
    }

    WriteSpotShadowMap(DummyShadowMap);
    WritePointShadowCubes(DummyShadowCube);
    WriteBinding(kReflectionCubesBinding, 0, ReflectionSampler, DummyReflectionCube);
    for (std::uint32_t slot = 0; slot < kMaxActiveProbeVolumes; ++slot)
        ResetProbeVolume(slot);
    return true;
}

void LightBindings::SetProbeVolume(std::uint32_t slot, ImageHandle r,
                                   ImageHandle g, ImageHandle b)
{
    if (slot >= kMaxActiveProbeVolumes || !IsValid())
        return;
    const std::uint32_t base = slot * kProbeVolumeChannelCount;
    WriteBinding(kProbeVolumesBinding, base + 0, ProbeSampler, r);
    WriteBinding(kProbeVolumesBinding, base + 1, ProbeSampler, g);
    WriteBinding(kProbeVolumesBinding, base + 2, ProbeSampler, b);
}

void LightBindings::ResetProbeVolume(std::uint32_t slot)
{
    if (slot >= kMaxActiveProbeVolumes || !IsValid())
        return;
    SetProbeVolume(slot, DummyProbeVolume, DummyProbeVolume, DummyProbeVolume);
}

bool LightBindings::CreateSamplers()
{
    VkSamplerCreateInfo shadowInfo = MakeClampedLinearSampler();
    shadowInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    shadowInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    shadowInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    shadowInfo.compareEnable = VK_TRUE;
    shadowInfo.compareOp = kNearestWins;
    shadowInfo.borderColor = kFarPlaneBorder;
    if (vkCreateSampler(Device, &shadowInfo, nullptr, &ShadowSampler) != VK_SUCCESS)
        return false;

    VkSamplerCreateInfo pointShadowInfo = MakeClampedLinearSampler();
    pointShadowInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    pointShadowInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    pointShadowInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    pointShadowInfo.compareEnable = VK_TRUE;
    pointShadowInfo.compareOp = kNearestWins;
    if (vkCreateSampler(Device, &pointShadowInfo, nullptr, &PointShadowSampler)
        != VK_SUCCESS)
    {
        return false;
    }

#ifdef SENCHA_ENABLE_RENDER_PROFILING
    VkSamplerCreateInfo rawShadowInfo = shadowInfo;
    rawShadowInfo.magFilter = VK_FILTER_NEAREST;
    rawShadowInfo.minFilter = VK_FILTER_NEAREST;
    rawShadowInfo.compareEnable = VK_FALSE;
    if (vkCreateSampler(Device, &rawShadowInfo, nullptr, &RawShadowSampler)
        != VK_SUCCESS)
    {
        return false;
    }

    VkSamplerCreateInfo rawPointShadowInfo = pointShadowInfo;
    rawPointShadowInfo.magFilter = VK_FILTER_NEAREST;
    rawPointShadowInfo.minFilter = VK_FILTER_NEAREST;
    rawPointShadowInfo.compareEnable = VK_FALSE;
    if (vkCreateSampler(Device, &rawPointShadowInfo, nullptr,
                        &RawPointShadowSampler) != VK_SUCCESS)
    {
        return false;
    }
#endif

    VkSamplerCreateInfo probeInfo = MakeClampedLinearSampler();
    probeInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    probeInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    probeInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(Device, &probeInfo, nullptr, &ProbeSampler) == VK_SUCCESS;
}

bool LightBindings::CreateDummies()
{
    constexpr VkImageUsageFlags kSampledDepth =
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    DummyShadowMap = CreateCleared(ImageCreateInfo{
        .Format = VK_FORMAT_D16_UNORM,
        .Extent = { 1, 1 },
        .Usage = kSampledDepth,
        .AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
        .DebugName = "Dummy shadow map",
    });
    DummyShadowCube = CreateCleared(ImageCreateInfo{
        .Format = VK_FORMAT_D16_UNORM,
        .Extent = { 1, 1 },
        .Usage = kSampledDepth,
        .AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
        .ViewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .ArrayLayers = 6,
        .DebugName = "Dummy shadow cube array",
    });
    DummyProbeVolume = CreateCleared(ImageCreateInfo{
        .Format = VK_FORMAT_R16G16B16A16_SFLOAT,
        .Extent = { 1, 1 },
        .ViewType = VK_IMAGE_VIEW_TYPE_3D,
        .DebugName = "Dummy probe volume",
    });
    DummyReflectionCube = CreateCleared(ImageCreateInfo{
        .Format = kReflectionCubeFormat,
        .Extent = { 1, 1 },
        .ViewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .ArrayLayers = kReflectionCubeFaces,
        .DebugName = "Dummy reflection cube array",
    });
    return DummyShadowMap.IsValid() && DummyShadowCube.IsValid() && DummyProbeVolume.IsValid()
        && DummyReflectionCube.IsValid();
}

ImageHandle LightBindings::CreateCleared(const ImageCreateInfo& info)
{
    const ImageHandle image = Images->Create(info);
    if (!image.IsValid() || ClearForSampling(image, info))
        return image;
    Images->Destroy(image);
    return {};
}

bool LightBindings::ClearForSampling(ImageHandle image, const ImageCreateInfo& info)
{
    const VkCommandBuffer cmd = Upload->Begin();
    if (cmd == VK_NULL_HANDLE)
        return false;

    VulkanBarriers::ImageTransition transition{};
    transition.Image = Images->GetImage(image);
    transition.AspectMask = info.AspectMask;
    transition.LayerCount = info.ArrayLayers;
    transition.OldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    transition.NewLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.SrcStage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_CLEAR_BIT;
    transition.SrcAccess = 0;
    transition.DstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    VulkanBarriers::TransitionImage(cmd, transition);

    const VkImageSubresourceRange whole{ info.AspectMask, 0, 1, 0, info.ArrayLayers };
    const VkClearColorValue black{};
    if (info.AspectMask == VK_IMAGE_ASPECT_DEPTH_BIT)
        vkCmdClearDepthStencilImage(cmd, transition.Image, transition.NewLayout, &kClearToFarPlane, 1, &whole);
    else
        vkCmdClearColorImage(cmd, transition.Image, transition.NewLayout, &black, 1, &whole);

    transition.OldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.NewLayout = Images->GetSampledLayout(image);
    transition.SrcStage = VK_PIPELINE_STAGE_2_CLEAR_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    transition.SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    transition.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    VulkanBarriers::TransitionImage(cmd, transition);
    return Upload->Submit(cmd);
}

bool LightBindings::CreateSetObjects()
{
    const VkDescriptorSetLayoutBinding bindings[] = {
        SampledImages(kSpotShadowAtlasBinding, 1),
        SampledImages(kPointShadowCubesBinding, 1),
        SampledImages(kProbeVolumesBinding, kMaxActiveProbeVolumes * kProbeVolumeChannelCount),
        SampledImages(kReflectionCubesBinding, 1),
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        SampledImages(kRawSpotShadowAtlasBinding, 1),
        SampledImages(kRawPointShadowCubesBinding, 1),
#endif
    };

    // Probe volumes come and go, and the reflection cubes are made, while frames holding this set are
    // in flight. No binding is partially bound, so each element names a live view at all times.
    constexpr std::uint32_t bindingCount = sizeof(bindings) / sizeof(bindings[0]);
    VkDescriptorBindingFlags bindingFlags[bindingCount] = {};
    bindingFlags[kProbeVolumesBinding] = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    bindingFlags[kReflectionCubesBinding] = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;

    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{};
    flagsInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flagsInfo.bindingCount = bindingCount;
    flagsInfo.pBindingFlags = bindingFlags;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.pNext = &flagsInfo;
    layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layoutInfo.bindingCount = bindingCount;
    layoutInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(Device, &layoutInfo, nullptr, &SetLayout) != VK_SUCCESS)
        return false;

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    for (const VkDescriptorSetLayoutBinding& binding : bindings)
        poolSize.descriptorCount += binding.descriptorCount;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(Device, &poolInfo, nullptr, &Pool) != VK_SUCCESS)
        return false;

    VkDescriptorSetAllocateInfo allocateInfo{};
    allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocateInfo.descriptorPool = Pool;
    allocateInfo.descriptorSetCount = 1;
    allocateInfo.pSetLayouts = &SetLayout;
    return vkAllocateDescriptorSets(Device, &allocateInfo, &Set) == VK_SUCCESS;
}

void LightBindings::WriteBinding(std::uint32_t binding, std::uint32_t arrayElement, VkSampler sampler,
                                 ImageHandle image)
{
    VkDescriptorImageInfo imageInfo{};
    imageInfo.sampler = sampler;
    imageInfo.imageView = Images->GetSampledView(image);
    imageInfo.imageLayout = Images->GetSampledLayout(image);

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = Set;
    write.dstBinding = binding;
    write.dstArrayElement = arrayElement;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(Device, 1, &write, 0, nullptr);
}

void LightBindings::WriteSpotShadowMap(ImageHandle image)
{
    WriteBinding(kSpotShadowAtlasBinding, 0, ShadowSampler, image);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    WriteBinding(kRawSpotShadowAtlasBinding, 0, RawShadowSampler, image);
#endif
}

void LightBindings::WritePointShadowCubes(ImageHandle image)
{
    WriteBinding(kPointShadowCubesBinding, 0, PointShadowSampler, image);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    WriteBinding(kRawPointShadowCubesBinding, 0, RawPointShadowSampler, image);
#endif
}

bool LightBindings::CreateAtlas()
{
    if (!IsValid())
        return false;
    if (Atlas.IsValid())
        return true;

    Atlas = CreateCleared(ImageCreateInfo{
        .Format = VK_FORMAT_D16_UNORM,
        .Extent = { kSpotShadowAtlasExtent, kSpotShadowAtlasExtent },
        .Usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
        .DebugName = "Spot shadow atlas",
    });
    if (!Atlas.IsValid())
        return false;

    AtlasLayout = Images->GetSampledLayout(Atlas);
    WriteSpotShadowMap(Atlas);
    return true;
}

bool LightBindings::CreateCubePool()
{
    if (!IsValid())
        return false;
    if (CubePool.IsValid())
        return true;

    constexpr std::uint32_t layerCount = kMaxPointShadows * kPointShadowFaceCount;
    CubePool = CreateCleared(ImageCreateInfo{
        .Format = VK_FORMAT_D16_UNORM,
        .Extent = { kPointShadowFaceExtent, kPointShadowFaceExtent },
        .Usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
        .ViewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .ArrayLayers = layerCount,
        .DebugName = "Point shadow cube pool",
    });
    if (!CubePool.IsValid())
        return false;

    for (std::uint32_t layer = 0; layer < layerCount; ++layer)
    {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = Images->GetImage(CubePool);
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = VK_FORMAT_D16_UNORM;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = layer;
        viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(Device, &viewInfo, nullptr, &CubeFaceViews[layer])
            != VK_SUCCESS)
        {
            DestroyCubeFaceViews();
            Images->Destroy(CubePool);
            CubePool = {};
            return false;
        }
    }

    CubeLayout = Images->GetSampledLayout(CubePool);
    WritePointShadowCubes(CubePool);
    return true;
}

bool LightBindings::CreateReflectionCubes()
{
    if (!IsValid())
        return false;
    if (ReflectionCubes.IsValid())
        return true;

    ReflectionCubes = CreateCleared(ImageCreateInfo{
        .Format = kReflectionCubeFormat,
        .Extent = { kReflectionCubeExtent, kReflectionCubeExtent },
        .Usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .ViewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .ArrayLayers = kMaxReflectionCubes * kReflectionCubeFaces,
        .DebugName = "Reflection cubes",
    });
    if (!ReflectionCubes.IsValid())
        return false;
    WriteBinding(kReflectionCubesBinding, 0, ReflectionSampler, ReflectionCubes);
    return true;
}

void LightBindings::DestroyCubeFaceViews()
{
    for (VkImageView& view : CubeFaceViews)
    {
        if (view != VK_NULL_HANDLE)
            vkDestroyImageView(Device, view, nullptr);
        view = VK_NULL_HANDLE;
    }
}

void LightBindings::Teardown()
{
    Set = VK_NULL_HANDLE;
    if (Pool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(Device, Pool, nullptr);
    Pool = VK_NULL_HANDLE;
    if (SetLayout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(Device, SetLayout, nullptr);
    SetLayout = VK_NULL_HANDLE;
    if (ShadowSampler != VK_NULL_HANDLE)
        vkDestroySampler(Device, ShadowSampler, nullptr);
    ShadowSampler = VK_NULL_HANDLE;
    if (PointShadowSampler != VK_NULL_HANDLE)
        vkDestroySampler(Device, PointShadowSampler, nullptr);
    PointShadowSampler = VK_NULL_HANDLE;
    if (ProbeSampler != VK_NULL_HANDLE)
        vkDestroySampler(Device, ProbeSampler, nullptr);
    ProbeSampler = VK_NULL_HANDLE;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (RawShadowSampler != VK_NULL_HANDLE)
        vkDestroySampler(Device, RawShadowSampler, nullptr);
    RawShadowSampler = VK_NULL_HANDLE;
    if (RawPointShadowSampler != VK_NULL_HANDLE)
        vkDestroySampler(Device, RawPointShadowSampler, nullptr);
    RawPointShadowSampler = VK_NULL_HANDLE;
#endif
    DestroyCubeFaceViews();
    for (ImageHandle* image : { &Atlas, &CubePool, &ReflectionCubes, &DummyShadowMap, &DummyShadowCube,
                                &DummyProbeVolume, &DummyReflectionCube })
    {
        if (Images != nullptr && image->IsValid())
            Images->Destroy(*image);
        *image = {};
    }
    ReflectionSampler = VK_NULL_HANDLE;
    AtlasLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    CubeLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    Images = nullptr;
    Upload = nullptr;
    Device = VK_NULL_HANDLE;
}

bool LightBindings::IsValid() const
{
    return SetLayout != VK_NULL_HANDLE
        && Set != VK_NULL_HANDLE
        && ShadowSampler != VK_NULL_HANDLE
        && PointShadowSampler != VK_NULL_HANDLE
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        && RawShadowSampler != VK_NULL_HANDLE
        && RawPointShadowSampler != VK_NULL_HANDLE
#endif
        && ProbeSampler != VK_NULL_HANDLE;
}

VkImage LightBindings::GetAtlasImage() const
{
    return Images != nullptr ? Images->GetImage(Atlas) : VK_NULL_HANDLE;
}

VkImageView LightBindings::GetAtlasView() const
{
    return Images != nullptr ? Images->GetView(Atlas) : VK_NULL_HANDLE;
}

VkImage LightBindings::GetCubePoolImage() const
{
    return Images != nullptr ? Images->GetImage(CubePool) : VK_NULL_HANDLE;
}

VkImage LightBindings::GetReflectionCubesImage() const
{
    return Images != nullptr ? Images->GetImage(ReflectionCubes) : VK_NULL_HANDLE;
}

VkImageView LightBindings::GetCubeFaceView(std::uint32_t slot,
                                           std::uint32_t face) const
{
    const std::uint32_t layer = slot * kPointShadowFaceCount + face;
    if (layer >= kMaxPointShadows * kPointShadowFaceCount)
        return VK_NULL_HANDLE;
    return CubeFaceViews[layer];
}

void LightBindings::TransitionAtlasForWrite(VkCommandBuffer commandBuffer)
{
    VulkanBarriers::ImageTransition transition{};
    transition.Image = GetAtlasImage();
    transition.OldLayout = AtlasLayout;
    transition.NewLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    transition.SrcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                        | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    transition.SrcAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    transition.DstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                         | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    VulkanBarriers::TransitionImage(commandBuffer, transition);
    AtlasLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
}

void LightBindings::TransitionAtlasForRead(VkCommandBuffer commandBuffer)
{
    VulkanBarriers::ImageTransition transition{};
    transition.Image = GetAtlasImage();
    transition.OldLayout = AtlasLayout;
    transition.NewLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    transition.SrcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                        | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    transition.SrcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    transition.AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    VulkanBarriers::TransitionImage(commandBuffer, transition);
    AtlasLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
}

void LightBindings::TransitionCubePoolForWrite(VkCommandBuffer commandBuffer)
{
    VulkanBarriers::ImageTransition transition{};
    transition.Image = GetCubePoolImage();
    transition.OldLayout = CubeLayout;
    transition.NewLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    transition.SrcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                        | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    transition.SrcAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    transition.DstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                         | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    transition.LayerCount = kMaxPointShadows * kPointShadowFaceCount;
    VulkanBarriers::TransitionImage(commandBuffer, transition);
    CubeLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
}

void LightBindings::TransitionCubePoolForRead(VkCommandBuffer commandBuffer)
{
    VulkanBarriers::ImageTransition transition{};
    transition.Image = GetCubePoolImage();
    transition.OldLayout = CubeLayout;
    transition.NewLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    transition.SrcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                        | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    transition.DstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    transition.SrcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    transition.AspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    transition.LayerCount = kMaxPointShadows * kPointShadowFaceCount;
    VulkanBarriers::TransitionImage(commandBuffer, transition);
    CubeLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
}
