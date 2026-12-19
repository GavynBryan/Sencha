#pragma once

#include <graphics/vulkan/VulkanFormat.h>

#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanImageService.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>

class VulkanPhysicalDeviceService;

//=============================================================================
// VulkanDepthTarget
//
// Owns a depth image and its view for use as the depth attachment in the main
// color pass, and for the passes after it to sample. The format is selected at
// construction by probing the physical device, before any image exists, so
// pipelines can be built against it.
//
// Recreate() is a no-op when the extent hasn't changed, making it safe to call
// every frame before recording the render pass.
//=============================================================================
class VulkanDepthTarget
{
public:
    VulkanDepthTarget(VulkanImageService& images, VulkanPhysicalDeviceService& physicalDevice);
    ~VulkanDepthTarget();

    VulkanDepthTarget(const VulkanDepthTarget&) = delete;
    VulkanDepthTarget& operator=(const VulkanDepthTarget&) = delete;
    VulkanDepthTarget(VulkanDepthTarget&&) = delete;
    VulkanDepthTarget& operator=(VulkanDepthTarget&&) = delete;

    void Create(VkExtent2D extent);
    void Destroy();
    void Recreate(VkExtent2D extent);

    [[nodiscard]] VkImage GetImage() const;
    [[nodiscard]] VkImageView GetView() const;
    // Its index for a shader that samples it, unfiltered, while it is laid out read only.
    // UINT32_MAX when it has no image or no slot. The image's own, so ask each frame.
    [[nodiscard]] std::uint32_t AcquireBindless(VulkanDescriptorCache& descriptors, VkSampler nearest);
    [[nodiscard]] VkFormat GetFormat() const { return Format; }

    // Whether the chosen format carries a stencil aspect. Authored UI clips to
    // rounded boundaries through it; a device that offered no stencil-bearing
    // depth format still runs, with that clipping degraded to a rectangle.
    [[nodiscard]] bool HasStencil() const { return FormatHasStencil(Format); }
    [[nodiscard]] VkExtent2D GetExtent() const { return Extent; }

private:
    VulkanImageService* Images = nullptr;
    VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;
    ImageHandle Handle{};
    VulkanDescriptorCache* Descriptors = nullptr;
    // Asked for once per image; invalid when there was no slot to have.
    std::optional<BindlessImageIndex> Bindless;
    VkExtent2D Extent{};

    [[nodiscard]] VkFormat ChooseDepthFormat() const;

    VkFormat Format = VK_FORMAT_UNDEFINED;
};
