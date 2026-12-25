#pragma once

#include <core/handle/HandlePool.h>
#include <core/logging/LoggingProvider.h>
#include <graphics/ImageHandle.h>
#include <graphics/vulkan/VulkanImageUploadValidation.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

class VulkanAllocatorService;
class VulkanDeletionQueueService;
class VulkanDeviceService;
class VulkanUploadContextService;

//=============================================================================
// VulkanImageService
//
// Owns every VkImage + default VkImageView the engine allocates. Images are
// addressed by opaque ImageHandle values with generational validation,
// mirroring VulkanBufferService.
//
// The service deliberately centers on the 90% path: 2D color images,
// single array layer, optional mip chain, default whole-image view.
// Cube-array images have mip chains too but no Upload: only the GPU writes
// them. 3D images support Upload (one region spanning all depth
// slices, for probe volumes) and have no mips.
//
// This service deals in Vulkan images, not "textures". A higher layer
// (resource cache / asset system) composes ImageHandles with sampler
// state into whatever Sencha-level Texture type the engine exposes to
// gameplay code.
//
// Upload() is synchronous, blocking on a fence, and transitions the image
// to VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL when it returns. The
// bindless sampled-image array in VulkanDescriptorCache expects every
// bound image to sit in that layout.
//
// Upload runs on the graphics queue to avoid queue-family ownership
// transfers. Same rationale as VulkanBufferService.
//=============================================================================
// ImageHandle lives in graphics/ImageHandle.h so holders can name it without
// the Vulkan headers; it arrives here through that include.

struct ImageCreateInfo
{
    VkFormat Format = VK_FORMAT_R8G8B8A8_SRGB;
    VkExtent2D Extent{};
    VkImageUsageFlags Usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImageAspectFlags AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t MipLevels = 1;          // 0 or 1 => single mip. >1 => explicit chain length.
    // The full chain, filled from the base: after Upload, and by RecordMipChain.
    bool GenerateMips = false;
    // Image dimensionality, driven by the default view: 2D (the common
    // case), CUBE_ARRAY (2D image, cube-compatible, ArrayLayers faces), or
    // 3D (Depth slices). Other view types are rejected.
    VkImageViewType ViewType = VK_IMAGE_VIEW_TYPE_2D;
    uint32_t Depth = 1;              // 3D only: extent depth
    uint32_t ArrayLayers = 1;        // CUBE_ARRAY only: total faces, multiple of 6
    const char* DebugName = nullptr;
};

// One level of some layers, for a pass that draws into them or writes them alone.
struct ImagePart
{
    VkImageViewType ViewType = VK_IMAGE_VIEW_TYPE_2D;
    uint32_t MipLevel = 0;
    uint32_t FirstLayer = 0;
    uint32_t LayerCount = 1;

    bool operator==(const ImagePart&) const = default;
};

class VulkanImageService
{
public:
    VulkanImageService(LoggingProvider& logging,
                       VulkanDeviceService& device,
                       VulkanAllocatorService& allocator,
                       VulkanUploadContextService& upload,
                       VulkanDeletionQueueService& deletionQueue);
    ~VulkanImageService();

    VulkanImageService(const VulkanImageService&) = delete;
    VulkanImageService& operator=(const VulkanImageService&) = delete;
    VulkanImageService(VulkanImageService&&) = delete;
    VulkanImageService& operator=(VulkanImageService&&) = delete;

    [[nodiscard]] bool IsValid() const { return Valid; }

    // -- Resource lifetime --------------------------------------------------

    [[nodiscard]] ImageHandle Create(const ImageCreateInfo& info);
    void Destroy(ImageHandle handle);

    // -- Data movement ------------------------------------------------------
    //
    // Upload tightly-packed pixel data for the base mip level. The service
    // handles the layout transitions and optional mip generation. On
    // success the image is left in SHADER_READ_ONLY_OPTIMAL.
    bool Upload(ImageHandle handle, const void* data, VkDeviceSize size);

    // One mip's extent and byte offset within the blob handed to UploadMips.
    // Owned by the upload-validation contract, which is where the copy
    // footprint these describe is computed.
    using MipUploadRegion = ImageMipUploadRegion;

    // Upload a pre-generated mip chain in one staging pass: `data` is the
    // packed blob, `regions` describe each level. For cooked textures — the
    // runtime never generates mips for them (docs/assets/pipeline.md,
    // Decision L) — so the image must have been created with an explicit
    // MipLevels count and GenerateMips off. On success the image is left in
    // SHADER_READ_ONLY_OPTIMAL.
    bool UploadMips(ImageHandle handle, const void* data, VkDeviceSize size,
                    std::span<const MipUploadRegion> regions);

    // For an image created with GenerateMips whose base is in TRANSFER_DST: fills each level from the one
    // above it, on every layer, and leaves them all for `readers` to sample. Whatever still reads what the
    // levels held must be among `readers` too, since it is waited for.
    void RecordMipChain(VkCommandBuffer cmd, ImageHandle handle, VkPipelineStageFlags2 readers);

    // -- Accessors ----------------------------------------------------------

    [[nodiscard]] VkImage GetImage(ImageHandle handle) const;
    [[nodiscard]] VkImageView GetView(ImageHandle handle) const;
    // Made when first asked for, and kept until the image is destroyed.
    [[nodiscard]] VkImageView GetPartView(ImageHandle handle, const ImagePart& part);
    // What a shader samples the image through, and the layout it must be in when one does. Only the
    // depth of an image that also holds stencil can be sampled, so there it is a view of its own.
    [[nodiscard]] VkImageView GetSampledView(ImageHandle handle) const;
    [[nodiscard]] VkImageLayout GetSampledLayout(ImageHandle handle) const;
    [[nodiscard]] VkFormat GetFormat(ImageHandle handle) const;
    [[nodiscard]] VkExtent2D GetExtent(ImageHandle handle) const;
    [[nodiscard]] uint32_t GetMipLevels(ImageHandle handle) const;

private:
    struct PartView
    {
        ImagePart Part;
        VkImageView View = VK_NULL_HANDLE;
    };

    struct ImageEntry
    {
        VkImage Image = VK_NULL_HANDLE;
        VkImageView View = VK_NULL_HANDLE;
        // Only when View cannot be sampled through.
        VkImageView DepthOnlyView = VK_NULL_HANDLE;
        std::vector<PartView> PartViews{};
        VmaAllocation Allocation = VK_NULL_HANDLE;
        VkFormat Format = VK_FORMAT_UNDEFINED;
        VkExtent2D Extent{};
        uint32_t Depth = 1;  // 3D images only; 1 otherwise
        VkImageAspectFlags AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        uint32_t MipLevels = 1;
        bool GenerateMips = false;
        VkImageViewType ViewType = VK_IMAGE_VIEW_TYPE_2D;
        uint32_t ArrayLayers = 1;
    };

    Logger& Log;
    VkDevice Device = VK_NULL_HANDLE;
    VmaAllocator Allocator = VK_NULL_HANDLE;
    VulkanUploadContextService* UploadCtx = nullptr;
    VulkanDeletionQueueService* DeletionQueue = nullptr;
    bool Valid = false;

    HandlePool<ImageHandleTag, ImageEntry> Entries;

    [[nodiscard]] static ImageUploadTarget DescribeTarget(const ImageEntry& entry);

    // The legality gauntlet over an ImageCreateInfo, logging the reason for a
    // refusal: extent, view-type support, 3D depth/layers, cube squareness and
    // layer multiples, and where mip chains are allowed.
    [[nodiscard]] bool ValidateCreateInfo(const ImageCreateInfo& info) const;
    // The explicit, generated, or single-level mip count `info` asks for.
    [[nodiscard]] static uint32_t ResolveMipLevels(const ImageCreateInfo& info);

    [[nodiscard]] VkImageView CreateView(const ImageEntry& entry, VkImageViewType type,
                                         const VkImageSubresourceRange& range);
    [[nodiscard]] VkImageView CreateWholeView(const ImageEntry& entry, VkImageAspectFlags aspects);
    [[nodiscard]] bool CreateViews(ImageEntry& entry, VkImageUsageFlags usage);
};
