#pragma once

#include <core/logging/LoggingProvider.h>
#include <graphics/PresentHistory.h>
#include <graphics/SwapchainImageLedger.h>
#include <graphics/vulkan/PresentationFramePlan.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/VulkanDepthTarget.h>
#include <graphics/vulkan/VulkanSurfaceService.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class SdlWindow;
class VulkanDeviceService;
class VulkanImageService;
class VulkanPhysicalDeviceService;
class VulkanQueueService;

// What a presentation's swapchain scope binds besides colour. Pipelines bake
// their attachment formats at Setup, so this is fixed when the presentation is
// created; the depth image itself is made the first frame the scope records.
struct PresentationDesc
{
    bool DepthStencil = true;
};

// Everything that exists once per window the renderer presents to: its
// surface and swapchain, the semaphores and per-image state that pace them,
// and the scene colour and depth its frames draw into. The window outlives it.
class PresentationTarget
{
public:
    struct Services
    {
        LoggingProvider* Logging = nullptr;
        VulkanDeviceService* Device = nullptr;
        VulkanPhysicalDeviceService* PhysicalDevice = nullptr;
        VulkanQueueService* Queues = nullptr;
        VulkanImageService* Images = nullptr;
    };

    PresentationTarget(const Services& services, std::unique_ptr<VulkanSurfaceService> surface,
                       SdlWindow& window, const PresentationDesc& desc, std::uint32_t framesInFlight);
    // The device must be done with every frame that used this presentation.
    ~PresentationTarget();

    PresentationTarget(const PresentationTarget&) = delete;
    PresentationTarget& operator=(const PresentationTarget&) = delete;

    [[nodiscard]] bool IsValid() const { return Valid; }
    [[nodiscard]] SdlWindow& Window() const { return *OwnerWindow; }
    [[nodiscard]] VulkanSwapchainService& Swapchain() const { return *Chain; }
    [[nodiscard]] const PresentationDesc& Desc() const { return Description; }

    [[nodiscard]] PresentationAvailability Availability() const;
    // True when the window's size moved away from the swapchain's.
    [[nodiscard]] bool ExtentChanged() const;
    void MarkNeedsRebuild() { RebuildPending = true; }
    // Recreates the swapchain at `extent` and forgets per-image state.
    bool Rebuild(WindowExtent extent);

    struct ImageState
    {
        VkSemaphore RenderFinished = VK_NULL_HANDLE;
        // The frame slot fence that last rendered into this image.
        VkFence InFlightFence = VK_NULL_HANDLE;
        VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };

    [[nodiscard]] VkSemaphore AcquireSemaphore(std::uint32_t frameSlot) const { return ImageAvailable[frameSlot]; }
    [[nodiscard]] ImageState* Image(std::uint32_t imageIndex);

    [[nodiscard]] PresentHistory& Presents() { return PresentLog; }
    [[nodiscard]] SwapchainImageLedger& ImageLedger() { return ImageUses; }
    [[nodiscard]] const SwapchainImageLedger& ImageLedger() const { return ImageUses; }

    // Null for a presentation declared without one.
    [[nodiscard]] VulkanDepthTarget* Depth() { return DepthAttachment.get(); }
    VkImageLayout DepthLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Made the first frame a scene draws here, and remade when `extent` moves.
    // Nullopt when the image cannot be created.
    [[nodiscard]] std::optional<RenderTargetView> AcquireSceneColor(const RendererServices& services,
                                                                    VkExtent2D extent);
    // Holds a copy of the opaque scene on a frame whose blended surfaces read its colour.
    [[nodiscard]] std::optional<RenderTargetView> AcquireSceneCopy(const RendererServices& services,
                                                                   VkExtent2D extent);
    // What the Mirrored phase draws, over a scene of `sceneExtent`.
    [[nodiscard]] std::optional<RenderTargetView> AcquireMirrored(const RendererServices& services,
                                                                  VkExtent2D sceneExtent);
    // Where Output and the application UI draw on a frame with screen effects, in
    // the presentation's own format so they blend as they do on the swapchain.
    [[nodiscard]] std::optional<RenderTargetView> AcquireScreenSource(const RendererServices& services,
                                                                      VkExtent2D extent, VkFormat format);
    // Call on each frame that does not acquire it; releases it after a quiet interval.
    void NoteSceneCopyUnused() { SceneCopy.NoteUnused(SceneTargets); }
    void NoteMirroredUnused() { Mirrored.NoteUnused(SceneTargets); }
    void NoteScreenSourceUnused() { ScreenSource.NoteUnused(SceneTargets); }
    bool ReportedNoOutputFeature = false;

    // What features recording into this presentation's swapchain scope are
    // set up with: its swapchain and its attachment formats. Stable for the
    // presentation's life, so a feature may keep the pointer.
    RendererServices SwapchainFeatureServices{};

private:
    // A target only some frames draw into: made on the first that does, remade when what it is
    // changes, and released once none has for a while.
    class OccasionalTarget
    {
    public:
        [[nodiscard]] std::optional<RenderTargetView> Acquire(const RendererServices& services,
                                                              RenderTargetStore& store, const RenderTargetDesc& desc);
        void NoteUnused(RenderTargetStore& store);

    private:
        RenderTargetId Id;
        VkFormat Format = VK_FORMAT_UNDEFINED;
        QuietInterval Quiet;
    };

    bool CreateImageState();
    void DestroyImageState();

    Logger& Log;
    VkDevice Device = VK_NULL_HANDLE;
    SdlWindow* OwnerWindow = nullptr;
    PresentationDesc Description;
    std::unique_ptr<VulkanSurfaceService> Surface;
    std::unique_ptr<VulkanSwapchainService> Chain;
    std::unique_ptr<VulkanDepthTarget> DepthAttachment;
    RenderTargetStore SceneTargets;
    RenderTargetId SceneColor;
    OccasionalTarget SceneCopy;
    OccasionalTarget Mirrored;
    OccasionalTarget ScreenSource;
    std::vector<VkSemaphore> ImageAvailable;
    PresentHistory PresentLog;
    SwapchainImageLedger ImageUses;
    std::vector<ImageState> Images;
    bool RebuildPending = false;
    bool Valid = false;
};
