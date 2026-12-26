#include <graphics/vulkan/PresentationTarget.h>

#include <volk.h>

#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanPhysicalDeviceService.h>
#include <graphics/vulkan/VulkanQueueService.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <platform/SdlWindow.h>

#include <algorithm>

PresentationTarget::PresentationTarget(const Services& services, std::unique_ptr<VulkanSurfaceService> surface,
                                       SdlWindow& window, const PresentationDesc& desc,
                                       std::uint32_t framesInFlight)
    : Log(services.Logging->GetLogger<PresentationTarget>())
    , Device(services.Device->GetDevice())
    , OwnerWindow(&window)
    , Description(desc)
    , Surface(std::move(surface))
{
    if (Surface == nullptr || !Surface->IsValid())
    {
        Log.Error("Cannot create a presentation: the window has no surface");
        return;
    }
    const std::optional<uint32_t> presentFamily = services.Queues->GetQueueFamilies().Present;
    if (!presentFamily.has_value()
        || !Surface->SupportsPresent(services.PhysicalDevice->GetPhysicalDevice(), *presentFamily))
    {
        Log.Error("Cannot create a presentation: the present queue cannot present to this window");
        return;
    }

    Chain = std::make_unique<VulkanSwapchainService>(*services.Logging, *services.Device, *services.PhysicalDevice,
                                                     *Surface, *services.Queues, window.GetExtent(), framesInFlight);
    if (!Chain->IsValid())
        return;
    if (desc.DepthStencil)
        DepthAttachment = std::make_unique<VulkanDepthTarget>(*services.Images, *services.PhysicalDevice);

    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    ImageAvailable.assign(framesInFlight, VK_NULL_HANDLE);
    for (VkSemaphore& semaphore : ImageAvailable)
    {
        if (vkCreateSemaphore(Device, &semaphoreInfo, nullptr, &semaphore) != VK_SUCCESS)
        {
            Log.Error("Failed to create a presentation's acquire semaphore");
            return;
        }
    }
    Valid = CreateImageState();
}

PresentationTarget::~PresentationTarget()
{
    DestroyImageState();
    for (VkSemaphore semaphore : ImageAvailable)
        if (semaphore != VK_NULL_HANDLE)
            vkDestroySemaphore(Device, semaphore, nullptr);
    // These images go through the image service's deletion queue, with no device
    // idle: a window closing mid-run retires them with the frames still in flight.
    // The swapchain must die before its surface, and the surface before the window.
    SceneTargets.Release();
    DepthAttachment.reset();
    Chain.reset();
    Surface.reset();
}

PresentationAvailability PresentationTarget::Availability() const
{
    return ClassifyPresentation(OwnerWindow->IsMinimized(), OwnerWindow->GetExtent(), RebuildPending);
}

bool PresentationTarget::ExtentChanged() const
{
    const WindowExtent window = OwnerWindow->GetExtent();
    const VkExtent2D chain = Chain->GetExtent();
    return window.Width != chain.width || window.Height != chain.height;
}

bool PresentationTarget::Rebuild(WindowExtent extent)
{
    if (!Chain->Recreate(extent))
        return false;
    // The recreate idled the device, so nothing is still using the old
    // chain's per-image objects.
    DestroyImageState();
    PresentLog.Clear();
    DepthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    RebuildPending = false;
    Valid = CreateImageState();
    return Valid;
}

std::optional<RenderTargetView> PresentationTarget::AcquireSceneColor(const RendererServices& services,
                                                                      VkExtent2D extent)
{
    if (!SceneColor.IsValid())
    {
        SceneTargets.Setup(services);
        SceneColor = SceneTargets.Create(RenderTargetDesc{
            .ColorFormat = kSceneColorFormat,
            .Read = RenderTargetRead::Bindless,
            .Sampler = services.Samplers->GetNearestClamp(),
            .DebugName = "scene_color",
            .Lifetime = RenderTargetLifetime::WithinFrame,
            .Transfers = VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        });
    }
    SceneTargets.SetExtent(SceneColor, extent);
    return SceneTargets.Acquire(SceneColor);
}

std::optional<RenderTargetView> PresentationTarget::OccasionalTarget::Acquire(const RendererServices& services,
                                                                              RenderTargetStore& store,
                                                                              const RenderTargetDesc& desc)
{
    Quiet.NoteUsed();
    if (Id.IsValid() && Format != desc.ColorFormat)
    {
        store.Destroy(Id);
        Id = {};
    }
    if (!Id.IsValid())
    {
        store.Setup(services);
        Id = store.Create(desc);
    }
    Format = desc.ColorFormat;
    store.SetExtent(Id, desc.Extent);
    return store.Acquire(Id);
}

void PresentationTarget::OccasionalTarget::NoteUnused(RenderTargetStore& store)
{
    if (Id.IsValid() && Quiet.NoteQuiet())
        store.Evict(Id);
}

std::optional<RenderTargetView> PresentationTarget::AcquireSceneCopy(const RendererServices& services,
                                                                     VkExtent2D extent)
{
    return SceneCopy.Acquire(services, SceneTargets, RenderTargetDesc{
        .Extent = extent,
        .ColorFormat = kSceneColorFormat,
        .Read = RenderTargetRead::Bindless,
        .Sampler = services.Samplers->GetLinearClamp(),
        .DebugName = "scene_copy",
        .Lifetime = RenderTargetLifetime::WithinFrame,
        .Transfers = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    });
}

std::optional<RenderTargetView> PresentationTarget::AcquireMirrored(const RendererServices& services,
                                                                    VkExtent2D sceneExtent)
{
    return Mirrored.Acquire(services, SceneTargets, RenderTargetDesc{
        .Extent = { std::max(sceneExtent.width / kMirroredImageDivisor, 1u),
                    std::max(sceneExtent.height / kMirroredImageDivisor, 1u) },
        .ColorFormat = kSceneColorFormat,
        .Read = RenderTargetRead::Bindless,
        .Sampler = services.Samplers->GetLinearClamp(),
        .DebugName = "mirrored",
        .Lifetime = RenderTargetLifetime::WithinFrame,
    });
}

std::optional<RenderTargetView> PresentationTarget::AcquireScreenSource(const RendererServices& services,
                                                                        VkExtent2D extent, VkFormat format)
{
    return ScreenSource.Acquire(services, SceneTargets, RenderTargetDesc{
        .Extent = extent,
        .ColorFormat = format,
        .Read = RenderTargetRead::Bindless,
        .Sampler = services.Samplers->GetLinearClamp(),
        .DebugName = "screen_source",
        .Lifetime = RenderTargetLifetime::WithinFrame,
    });
}

PresentationTarget::ImageState* PresentationTarget::Image(std::uint32_t imageIndex)
{
    return imageIndex < Images.size() ? &Images[imageIndex] : nullptr;
}

bool PresentationTarget::CreateImageState()
{
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    Images.assign(Chain->GetImageCount(), ImageState{});
    ImageUses.Reset(Chain->GetImageCount());
    for (ImageState& image : Images)
    {
        if (vkCreateSemaphore(Device, &semaphoreInfo, nullptr, &image.RenderFinished) != VK_SUCCESS)
        {
            Log.Error("Failed to create a presentation's render-finished semaphore");
            return false;
        }
    }
    return true;
}

void PresentationTarget::DestroyImageState()
{
    for (ImageState& image : Images)
        if (image.RenderFinished != VK_NULL_HANDLE)
            vkDestroySemaphore(Device, image.RenderFinished, nullptr);
    Images.clear();
}
