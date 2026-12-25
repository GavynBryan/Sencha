#include <graphics/vulkan/VulkanImageService.h>

#include <volk.h>

#include <graphics/vulkan/VulkanAllocatorService.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <graphics/vulkan/VulkanDeletionQueueService.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanUploadContextService.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <memory>
#include <utility>

namespace
{
    // The stages VulkanDescriptorCache shows the bindless images to.
    constexpr VkPipelineStageFlags2 kBindlessReaders =
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;

    uint32_t FloorLog2(uint32_t v)
    {
        uint32_t r = 0;
        while (v >>= 1) ++r;
        return r;
    }

    uint32_t MaxMipLevels(VkExtent2D extent)
    {
        const uint32_t m = std::max(extent.width, extent.height);
        return m == 0 ? 1u : FloorLog2(m) + 1u;
    }

    // A host-visible buffer holding one upload's bytes for the life of the
    // submission. Both upload paths need exactly this and used to spell it out
    // twice, including the destroy on every early return.
    class StagingBuffer
    {
    public:
        StagingBuffer(VmaAllocator allocator, const void* data, VkDeviceSize size)
            : Allocator(allocator)
        {
            VkBufferCreateInfo bufferInfo{};
            bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bufferInfo.size = size;
            bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

            VmaAllocationCreateInfo allocInfo{};
            allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
                            | VMA_ALLOCATION_CREATE_MAPPED_BIT;

            VmaAllocationInfo mapped{};
            Result = vmaCreateBuffer(
                Allocator, &bufferInfo, &allocInfo, &Buffer, &Allocation, &mapped);
            if (Result != VK_SUCCESS)
                return;

            std::memcpy(mapped.pMappedData, data, static_cast<size_t>(size));
            vmaFlushAllocation(Allocator, Allocation, 0, size);
        }

        ~StagingBuffer()
        {
            if (Buffer != VK_NULL_HANDLE)
                vmaDestroyBuffer(Allocator, Buffer, Allocation);
        }

        StagingBuffer(const StagingBuffer&) = delete;
        StagingBuffer& operator=(const StagingBuffer&) = delete;
        StagingBuffer(StagingBuffer&&) = delete;
        StagingBuffer& operator=(StagingBuffer&&) = delete;

        [[nodiscard]] bool IsValid() const { return Result == VK_SUCCESS; }
        // For a submission still reading this buffer after its wait timed out.
        void Abandon() { Buffer = VK_NULL_HANDLE; }
        [[nodiscard]] VkResult GetResult() const { return Result; }
        [[nodiscard]] VkBuffer Get() const { return Buffer; }

    private:
        VmaAllocator Allocator = VK_NULL_HANDLE;
        VkBuffer Buffer = VK_NULL_HANDLE;
        VmaAllocation Allocation = VK_NULL_HANDLE;
        VkResult Result = VK_ERROR_INITIALIZATION_FAILED;
    };

    // Both upload paths bracket their copies with a transition covering every
    // mip of the image at once. The color aspect is hardcoded because the copy
    // and the mip blit are color-only; the upload validator refuses anything
    // else, so these stay in agreement with what is actually recorded.
    //
    // ImageTransition is already the descriptor for this, so each transition
    // fills one directly rather than routing through a general helper that
    // would only ever be called these two ways.
    VulkanBarriers::ImageTransition WholeChain(VkImage image, uint32_t mipLevels)
    {
        VulkanBarriers::ImageTransition t{};
        t.Image = image;
        t.AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        t.BaseMipLevel = 0;
        t.LevelCount = mipLevels;
        return t;
    }

    void TransitionChainToTransferDst(VkCommandBuffer cmd, VkImage image, uint32_t mipLevels)
    {
        VulkanBarriers::ImageTransition t = WholeChain(image, mipLevels);
        t.OldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        t.NewLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        t.SrcStage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_COPY_BIT;
        t.SrcAccess = 0;
        t.DstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        VulkanBarriers::TransitionImage(cmd, t);
    }

    void TransitionChainToShaderRead(VkCommandBuffer cmd, VkImage image, uint32_t mipLevels)
    {
        VulkanBarriers::ImageTransition t = WholeChain(image, mipLevels);
        t.OldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        t.NewLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        t.SrcStage = VK_PIPELINE_STAGE_2_COPY_BIT;
        t.DstStage = kBindlessReaders;
        t.SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        t.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        VulkanBarriers::TransitionImage(cmd, t);
    }

    struct MipLevel
    {
        VkImage Image = VK_NULL_HANDLE;
        VkExtent2D BaseExtent{};
        uint32_t Layers = 1;
        uint32_t Level = 0;
    };

    struct LevelUse
    {
        VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkPipelineStageFlags2 Stages = 0;
        VkAccessFlags2 Access = 0;
    };

    void TransitionLevel(VkCommandBuffer cmd, const MipLevel& level, const LevelUse& from, const LevelUse& to)
    {
        VulkanBarriers::TransitionImage(cmd, {
            .Image = level.Image,
            .OldLayout = from.Layout,
            .NewLayout = to.Layout,
            .SrcStage = from.Stages,
            .DstStage = to.Stages,
            .SrcAccess = from.Access,
            .DstAccess = to.Access,
            .BaseMipLevel = level.Level,
            .LayerCount = level.Layers,
        });
    }

    void BlitLevel(VkCommandBuffer cmd, const MipLevel& from, const MipLevel& to)
    {
        const auto layersOf = [](const MipLevel& level)
        { return VkImageSubresourceLayers{ VK_IMAGE_ASPECT_COLOR_BIT, level.Level, 0, level.Layers }; };
        const auto cornerOf = [](const MipLevel& level)
        {
            return VkOffset3D{ static_cast<int32_t>(MipExtent(level.BaseExtent.width, level.Level)),
                               static_cast<int32_t>(MipExtent(level.BaseExtent.height, level.Level)), 1 };
        };
        const VkImageBlit blit{
            .srcSubresource = layersOf(from),
            .srcOffsets = { {}, cornerOf(from) },
            .dstSubresource = layersOf(to),
            .dstOffsets = { {}, cornerOf(to) },
        };
        vkCmdBlitImage(cmd, from.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.Image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }
}

VulkanImageService::VulkanImageService(
    LoggingProvider& logging,
    VulkanDeviceService& device,
    VulkanAllocatorService& allocator,
    VulkanUploadContextService& upload,
    VulkanDeletionQueueService& deletionQueue)
    : Log(logging.GetLogger<VulkanImageService>())
    , Device(device.GetDevice())
    , Allocator(allocator.GetAllocator())
    , UploadCtx(&upload)
    , DeletionQueue(&deletionQueue)
{
    if (!device.IsValid() || !allocator.IsValid() || !upload.IsValid())
    {
        Log.Error("Cannot create VulkanImageService: upstream Vulkan services not valid");
        return;
    }

    Valid = true;
}

VulkanImageService::~VulkanImageService()
{
    Entries.ForEach([this](ImageHandle, const ImageEntry& entry) {
        for (const PartView& part : entry.PartViews)
            vkDestroyImageView(Device, part.View, nullptr);
        vkDestroyImageView(Device, entry.DepthOnlyView, nullptr);
        vkDestroyImageView(Device, entry.View, nullptr);
        vmaDestroyImage(Allocator, entry.Image, entry.Allocation);
    });
}

bool VulkanImageService::ValidateCreateInfo(const ImageCreateInfo& info) const
{
    if (info.Extent.width == 0 || info.Extent.height == 0)
    {
        Log.Error("ImageCreateInfo must specify nonzero extent");
        return false;
    }

    const bool is3d = info.ViewType == VK_IMAGE_VIEW_TYPE_3D;
    const bool isCubeArray = info.ViewType == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    if (!is3d && !isCubeArray && info.ViewType != VK_IMAGE_VIEW_TYPE_2D)
    {
        Log.Error("ImageCreateInfo view type {} is not supported",
                  static_cast<int>(info.ViewType));
        return false;
    }
    if (is3d && (info.Depth == 0 || info.ArrayLayers != 1))
    {
        Log.Error("3D images need a nonzero depth and a single array layer");
        return false;
    }
    if (isCubeArray
        && (info.ArrayLayers == 0 || info.ArrayLayers % 6 != 0
            || info.Extent.width != info.Extent.height))
    {
        Log.Error("Cube-array images need square extents and a multiple of six layers");
        return false;
    }
    if (is3d && (info.GenerateMips || info.MipLevels > 1))
    {
        Log.Error("3D images have no mip chains");
        return false;
    }
    return true;
}

uint32_t VulkanImageService::ResolveMipLevels(const ImageCreateInfo& info)
{
    if (info.GenerateMips)
        return MaxMipLevels(info.Extent);
    return info.MipLevels == 0 ? 1u : info.MipLevels;
}

ImageHandle VulkanImageService::Create(const ImageCreateInfo& info)
{
    if (!ValidateCreateInfo(info))
        return {};

    const bool is3d = info.ViewType == VK_IMAGE_VIEW_TYPE_3D;
    const bool isCubeArray = info.ViewType == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    const uint32_t mipLevels = ResolveMipLevels(info);

    // Ensure usage is consistent with requested behavior.
    VkImageUsageFlags usage = info.Usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (info.GenerateMips)
    {
        // vkCmdBlitImage needs src + dst on the same image across mips.
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = is3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    imageInfo.flags =
        isCubeArray ? static_cast<VkImageCreateFlags>(VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) : 0u;
    imageInfo.format = info.Format;
    imageInfo.extent = { info.Extent.width, info.Extent.height, is3d ? info.Depth : 1u };
    imageInfo.mipLevels = mipLevels;
    imageInfo.arrayLayers = info.ArrayLayers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;

    const VkResult result = vmaCreateImage(
        Allocator, &imageInfo, &allocInfo, &image, &allocation, nullptr);
    if (result != VK_SUCCESS)
    {
        Log.Error("vmaCreateImage failed ({})", static_cast<int>(result));
        return {};
    }

    if (info.DebugName != nullptr)
    {
        vmaSetAllocationName(Allocator, allocation, info.DebugName);
        VulkanDebugLabels::NameObject(Device, VK_OBJECT_TYPE_IMAGE,
                                      reinterpret_cast<std::uint64_t>(image),
                                      info.DebugName);
    }

    ImageEntry entry{
        .Image = image,
        .Allocation = allocation,
        .Format = info.Format,
        .Extent = info.Extent,
        .Depth = is3d ? info.Depth : 1u,
        .AspectMask = info.AspectMask,
        .MipLevels = mipLevels,
        .GenerateMips = info.GenerateMips,
        .ViewType = info.ViewType,
        .ArrayLayers = info.ArrayLayers,
    };
    if (!CreateViews(entry, usage))
    {
        vmaDestroyImage(Allocator, image, allocation);
        return {};
    }
    return Entries.Emplace(std::move(entry));
}

VkImageView VulkanImageService::CreateView(const ImageEntry& entry, VkImageViewType type,
                                           const VkImageSubresourceRange& range)
{
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = entry.Image;
    viewInfo.viewType = type;
    viewInfo.format = entry.Format;
    viewInfo.subresourceRange = range;

    VkImageView view = VK_NULL_HANDLE;
    const VkResult result = vkCreateImageView(Device, &viewInfo, nullptr, &view);
    if (result != VK_SUCCESS)
        Log.Error("vkCreateImageView failed ({})", static_cast<int>(result));
    return view;
}

VkImageView VulkanImageService::CreateWholeView(const ImageEntry& entry, VkImageAspectFlags aspects)
{
    return CreateView(entry, entry.ViewType, { aspects, 0, entry.MipLevels, 0, entry.ArrayLayers });
}

bool VulkanImageService::CreateViews(ImageEntry& entry, VkImageUsageFlags usage)
{
    entry.View = CreateWholeView(entry, entry.AspectMask);
    if (entry.View == VK_NULL_HANDLE)
        return false;
    const bool sampledDepth = (usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0
        && entry.AspectMask == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    if (!sampledDepth)
        return true;
    entry.DepthOnlyView = CreateWholeView(entry, VK_IMAGE_ASPECT_DEPTH_BIT);
    if (entry.DepthOnlyView != VK_NULL_HANDLE)
        return true;
    vkDestroyImageView(Device, entry.View, nullptr);
    entry.View = VK_NULL_HANDLE;
    return false;
}

void VulkanImageService::Destroy(ImageHandle handle)
{
    const std::unique_ptr<ImageEntry> entry = Entries.Release(handle);
    if (entry == nullptr) return;

    // Defer the physical destroy until the GPU has retired all command buffers
    // that could reference these handles.
    for (const PartView& part : entry->PartViews)
        DeletionQueue->EnqueueImageDestroy({ .Device = Device, .View = part.View });
    DeletionQueue->EnqueueImageDestroy({ Device, Allocator, entry->View, entry->DepthOnlyView, entry->Image,
                                         entry->Allocation });
}

VkImage VulkanImageService::GetImage(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    return entry ? entry->Image : VK_NULL_HANDLE;
}

VkImageView VulkanImageService::GetView(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    return entry ? entry->View : VK_NULL_HANDLE;
}

VkImageView VulkanImageService::GetPartView(ImageHandle handle, const ImagePart& part)
{
    ImageEntry* entry = Entries.Find(handle);
    if (entry == nullptr)
        return VK_NULL_HANDLE;
    assert(part.MipLevel < entry->MipLevels && part.FirstLayer + part.LayerCount <= entry->ArrayLayers
           && "The part lies within the image");
    const auto made = std::ranges::find(entry->PartViews, part, &PartView::Part);
    if (made != entry->PartViews.end())
        return made->View;

    const VkImageView view = CreateView(
        *entry, part.ViewType, { entry->AspectMask, part.MipLevel, 1, part.FirstLayer, part.LayerCount });
    if (view != VK_NULL_HANDLE)
        entry->PartViews.push_back({ part, view });
    return view;
}

VkImageView VulkanImageService::GetSampledView(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    if (entry == nullptr)
        return VK_NULL_HANDLE;
    return entry->DepthOnlyView != VK_NULL_HANDLE ? entry->DepthOnlyView : entry->View;
}

VkImageLayout VulkanImageService::GetSampledLayout(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    const bool depth = entry != nullptr && (entry->AspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    return depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

VkFormat VulkanImageService::GetFormat(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    return entry ? entry->Format : VK_FORMAT_UNDEFINED;
}

VkExtent2D VulkanImageService::GetExtent(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    return entry ? entry->Extent : VkExtent2D{};
}

uint32_t VulkanImageService::GetMipLevels(ImageHandle handle) const
{
    const auto* entry = Entries.Find(handle);
    return entry ? entry->MipLevels : 0;
}

ImageUploadTarget VulkanImageService::DescribeTarget(const ImageEntry& entry)
{
    return ImageUploadTarget{
        .Format = entry.Format,
        .Extent = entry.Extent,
        .Depth = entry.Depth,
        .MipLevels = entry.MipLevels,
        .ArrayLayers = entry.ArrayLayers,
        .ViewType = entry.ViewType,
        .AspectMask = entry.AspectMask,
        .GenerateMips = entry.GenerateMips,
    };
}

bool VulkanImageService::Upload(ImageHandle handle, const void* data, VkDeviceSize size)
{
    if (data == nullptr || size == 0) return false;

    auto* entry = Entries.Find(handle);
    if (entry == nullptr)
    {
        Log.Error("Upload: invalid ImageHandle");
        return false;
    }
    if (const ImageUploadCheck check = ValidateImageUpload(DescribeTarget(*entry), size); !check)
    {
        Log.Error("{}", check.Error);
        return false;
    }

    StagingBuffer staging(Allocator, data, size);
    if (!staging.IsValid())
    {
        Log.Error("image upload: staging vmaCreateBuffer failed ({})",
                  static_cast<int>(staging.GetResult()));
        return false;
    }

    VkCommandBuffer cmd = UploadCtx->Begin();
    if (cmd == VK_NULL_HANDLE)
        return false;

    // RecordMipChain makes the levels it fills ready itself.
    TransitionChainToTransferDst(cmd, entry->Image, entry->GenerateMips ? 1u : entry->MipLevels);

    // Copy staging into base mip.
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = { 0, 0, 0 };
    region.imageExtent = { entry->Extent.width, entry->Extent.height, entry->Depth };

    vkCmdCopyBufferToImage(
        cmd, staging.Get(), entry->Image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    if (entry->GenerateMips)
        RecordMipChain(cmd, handle, kBindlessReaders);
    else
        TransitionChainToShaderRead(cmd, entry->Image, entry->MipLevels);

    const bool ok = UploadCtx->Submit(cmd);
    if (UploadCtx->IsWedged())
        staging.Abandon();
    return ok;
}

bool VulkanImageService::UploadMips(ImageHandle handle, const void* data, VkDeviceSize size,
                                    std::span<const MipUploadRegion> regions)
{
    if (data == nullptr || size == 0 || regions.empty()) return false;

    auto* entry = Entries.Find(handle);
    if (entry == nullptr)
    {
        Log.Error("UploadMips: invalid ImageHandle");
        return false;
    }
    if (const ImageUploadCheck check = ValidateImageMipUpload(DescribeTarget(*entry), size, regions);
        !check)
    {
        Log.Error("{}", check.Error);
        return false;
    }

    StagingBuffer staging(Allocator, data, size);
    if (!staging.IsValid())
    {
        Log.Error("mip upload: staging vmaCreateBuffer failed ({})",
                  static_cast<int>(staging.GetResult()));
        return false;
    }

    VkCommandBuffer cmd = UploadCtx->Begin();
    if (cmd == VK_NULL_HANDLE)
        return false;

    TransitionChainToTransferDst(cmd, entry->Image, entry->MipLevels);

    std::vector<VkBufferImageCopy> copies;
    copies.reserve(regions.size());
    for (const MipUploadRegion& region : regions)
    {
        VkBufferImageCopy copy{};
        copy.bufferOffset = region.Offset;
        copy.bufferRowLength = 0;
        copy.bufferImageHeight = 0;
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.mipLevel = region.MipLevel;
        copy.imageSubresource.baseArrayLayer = 0;
        copy.imageSubresource.layerCount = 1;
        copy.imageOffset = { 0, 0, 0 };
        copy.imageExtent = { region.Width, region.Height, 1 };
        copies.push_back(copy);
    }

    vkCmdCopyBufferToImage(
        cmd, staging.Get(), entry->Image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        static_cast<uint32_t>(copies.size()), copies.data());

    TransitionChainToShaderRead(cmd, entry->Image, entry->MipLevels);

    const bool ok = UploadCtx->Submit(cmd);
    if (UploadCtx->IsWedged())
        staging.Abandon();
    return ok;
}

void VulkanImageService::RecordMipChain(VkCommandBuffer cmd, ImageHandle handle, VkPipelineStageFlags2 readers)
{
    const ImageEntry* entry = Entries.Find(handle);
    assert(entry != nullptr && entry->GenerateMips && "Only an image that generates its mips may be blitted from");

    const LevelUse outOfDate{ VK_IMAGE_LAYOUT_UNDEFINED, readers, 0 };
    const LevelUse written{ VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT };
    const LevelUse blitted{ VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_BLIT_BIT,
                            VK_ACCESS_2_TRANSFER_READ_BIT };
    const LevelUse sampled{ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, readers, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };

    const MipLevel base{ entry->Image, entry->Extent, entry->ArrayLayers, 0 };
    MipLevel above = base;
    for (uint32_t level = 1; level < entry->MipLevels; ++level)
    {
        MipLevel below = base;
        below.Level = level;
        TransitionLevel(cmd, above, written, blitted);
        TransitionLevel(cmd, below, outOfDate, written);
        BlitLevel(cmd, above, below);
        TransitionLevel(cmd, above, blitted, sampled);
        above = below;
    }
    TransitionLevel(cmd, above, written, sampled);
}
