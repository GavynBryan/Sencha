#include <graphics/vulkan/GraphicsServices.h>

#include <volk.h>

#include <graphics/FramesInFlight.h>
#include <platform/SdlWindow.h>
#include <platform/SdlWindowService.h>

#include <vulkan/vulkan.h>

VulkanBootstrapPolicy GraphicsServices::BuildPolicy(const EngineConfig& config,
                                                    SdlWindowService& windows)
{
    VulkanBootstrapPolicy policy;
    policy.AppName = config.App.Name;
    policy.EnableValidation = config.Graphics.EnableValidation;
    policy.ValidateSynchronization = config.Graphics.ValidateSynchronization;
    policy.ValidateGpuAssisted = config.Graphics.ValidateGpuAssisted;
    policy.ValidateBestPractices = config.Graphics.ValidateBestPractices;
    policy.DeviceIndex = config.Graphics.DeviceIndex;
    policy.RequiredQueues.Present = true;
    // LinkedViewSurfacePass draws the main view's surfaces with depth clamp.
    policy.DeviceFeatures.depthClamp = VK_TRUE;
    policy.RequiredInstanceExtensions = windows.GetRequiredVulkanInstanceExtensions();
    policy.RequiredDeviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    policy.OptionalDeviceFeatures.shaderClipDistance = config.Graphics.ClipDistance ? VK_TRUE : VK_FALSE;

    // present_id + present_wait report when a present reaches the display, for
    // latency estimates only. Optional because macOS/MoltenVK and older drivers lack them.
    policy.OptionalDeviceExtensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
    policy.OptionalDeviceExtensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    return policy;
}

GpuFrameScratch::Config GraphicsServices::BuildScratchConfig(const EngineConfig& config)
{
    const EngineGraphicsConfig& graphics = config.Graphics;
    GpuFrameScratch::Config scratch;
    scratch.BytesPerFrame = graphics.FrameScratchBytesPerFrame;
    const auto budget = [&](ScratchPool pool) -> ScratchPoolBudget& {
        return scratch.Pools[static_cast<std::size_t>(pool)];
    };
    budget(ScratchPool::MainView).Floor = graphics.ScratchViewFloorBytes;
    budget(ScratchPool::World).Floor = graphics.ScratchWorldFloorBytes;
    budget(ScratchPool::Ui).Floor = graphics.ScratchUiFloorBytes;
    budget(ScratchPool::Skinning).Floor = graphics.ScratchSkinningFloorBytes;
    budget(ScratchPool::Skinning).Cap = graphics.ScratchSkinningCapBytes;
    return scratch;
}

std::uint32_t GraphicsServices::ResolveFramesInFlight(const EngineConfig& config)
{
    return ClampFramesInFlight(config.Graphics.FramesInFlight);
}

GraphicsServices::GraphicsServices(LoggingProvider& logging,
                                   const EngineConfig& config,
                                   SdlWindow& window,
                                   SdlWindowService& windows)
    : GraphicsServices(logging, BuildPolicy(config, windows), ResolveFramesInFlight(config),
                       BuildScratchConfig(config), window)
{
    SkinnedPoseDispatchesPerFrame = config.Graphics.SkinnedPoseDispatchesPerFrame;
    SkinnedPaletteBytesPerFrame = config.Graphics.ScratchSkinningCapBytes;
    // Reported once here rather than by the clamp, which stays pure. Silence
    // would leave a configured 8 running as 4 with no way to tell from a log.
    const std::uint32_t requested = config.Graphics.FramesInFlight;
    const std::uint32_t resolved = ResolveFramesInFlight(config);
    if (requested != resolved)
    {
        logging.GetLogger<GraphicsServices>().Warn(
            "graphics.framesInFlight {} is outside the supported range [{}, {}]; using {}",
            requested, kMinFramesInFlight, kMaxFramesInFlight, resolved);
    }
}

GraphicsServices::GraphicsServices(LoggingProvider& logging,
                                   const VulkanBootstrapPolicy& policy,
                                   std::uint32_t framesInFlight,
                                   const GpuFrameScratch::Config& scratch,
                                   SdlWindow& window)
    : Instance(logging, policy)
    , PrimarySurface(std::make_unique<VulkanSurfaceService>(logging, Instance, window))
    , PhysicalDevice(logging, Instance, policy, PrimarySurface.get())
    , Device(logging, PhysicalDevice, policy)
    , Queues(logging, Device, PhysicalDevice, policy)
    , Allocator(logging, Instance, PhysicalDevice, Device)
    , Upload(logging, Device, Queues)
    , DeletionQueue(logging, framesInFlight)
    , Buffers(logging, Device, Allocator, Upload, DeletionQueue)
    , Images(logging, Device, Allocator, Upload, DeletionQueue)
    , Samplers(logging, Device)
    , Shaders(logging, Device)
    , Pipelines(logging, Device, Shaders)
    , Descriptors(logging, Device, Buffers, Images)
    , Scratch(logging, Device, PhysicalDevice, Buffers,
              GpuFrameScratch::Config{ .FramesInFlight = framesInFlight,
                                          .BytesPerFrame = scratch.BytesPerFrame,
                                          .Pools = scratch.Pools })
    , Frames(VulkanFrameService::Services{ .Logging = &logging,
                                           .Instance = &Instance,
                                           .PhysicalDevice = &PhysicalDevice,
                                           .Device = &Device,
                                           .Queues = &Queues,
                                           .Images = &Images,
                                           .DeletionQueue = &DeletionQueue },
             std::move(PrimarySurface), window, framesInFlight)
    , MainRenderer(logging, Device, PhysicalDevice, Queues, Frames, Allocator,
                   Buffers, Images, Samplers, Shaders, Pipelines, Descriptors, Scratch, Upload)
{
}

void GraphicsServices::WaitIdle() const
{
    if (Device.GetDevice() != VK_NULL_HANDLE)
        vkDeviceWaitIdle(Device.GetDevice());
}

bool GraphicsServices::IsValid() const
{
    return Instance.IsValid()
        && PhysicalDevice.IsValid()
        && Device.IsValid()
        && Queues.IsValid()
        && Allocator.IsValid()
        && Upload.IsValid()
        && Buffers.IsValid()
        && Images.IsValid()
        && Samplers.IsValid()
        && Shaders.IsValid()
        && Pipelines.IsValid()
        && Descriptors.IsValid()
        && Scratch.IsValid()
        && Frames.IsValid()
        && MainRenderer.IsValid();
}
