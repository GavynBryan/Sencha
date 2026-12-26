#pragma once

#include <string>

#include <core/logging/LoggingProvider.h>
#include <graphics/RenderFeature.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/UndrawnDecalLog.h>
#include <graphics/PresentationId.h>
#include <graphics/vulkan/FeatureRegistrationOrder.h>
#include <graphics/vulkan/FrameImageCapture.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/UiTextureResidency.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <graphics/vulkan/VulkanFrameService.h>
#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>

class VulkanDeviceService;
class VulkanPhysicalDeviceService;
class VulkanQueueService;
class VulkanSwapchainService;
class VulkanAllocatorService;
class VulkanBufferService;
class VulkanImageService;
class VulkanSamplerCache;
class VulkanShaderCache;
class VulkanPipelineCache;
class VulkanDescriptorCache;
class GpuFrameScratch;
class VulkanUploadContextService;
class SdlWindow;
struct PresentationDesc;
struct RenderInstrumentation;
struct RenderTargetView;

//=============================================================================
// Renderer
//
// Top-level render facade. Owns an ordered list of IRenderFeature instances
// organized into phases and drives them through a single DrawFrame() call.
//
// Design constraints Sencha locks in at this layer:
//
//   * Features are owned by the Renderer (unique_ptr). Setup() runs once, at
//     AddFeature time or at the batch commit for a staged feature; Teardown()
//     runs in the Renderer destructor, in reverse resolved order, before any
//     Vulkan service is torn down -- or earlier at RemoveFeature, which is how
//     a host tears a feature down while state it borrows is still alive.
//
//   * The per-frame path is flat. OnDraw() receives a small, cache-dense
//     FrameContext and nothing else -- there are no service lookups in
//     the hot loop. Features are expected to cache direct pointers during
//     Setup() from the RendererServices bundle.
//
//   * Phase-aware from day one. Even with only MainColor implemented today,
//     every feature is bucketed by the phase it reports, so adding offscreen
//     / shadow / UI phases later doesn't churn the feature interface.
//
//   * Features are added after the device exists. GraphicsServices builds its
//     own VulkanBootstrapPolicy and brings up the Vulkan stack during
//     Engine::Initialize, which runs before any game hook that could
//     construct a feature; features are then handed over via AddFeature() and
//     acquire their GPU resources in Setup(). A feature that needs a device
//     extension or feature bit would need a hook at engine configuration
//     time, before the device is built -- there is no such hook today.
//=============================================================================

// RenderPhase, IRenderFeature, RenderFeatureServices, and RenderFrame live in
// graphics/RenderFeature.h -- the neutral feature contract. What follows here
// is the Vulkan side of it: the backend bundle behind
// RenderFeatureServices::Backend and the recording state behind
// RenderFrame::Backend.

// Direct service pointers behind the feature contract. Recording passes cache
// whichever ones they need at Setup and never reach for engine services again.
struct RendererServices
{
    LoggingProvider* Logging = nullptr;
    VulkanDeviceService* Device = nullptr;
    VulkanPhysicalDeviceService* PhysicalDevice = nullptr;
    VulkanQueueService* Queues = nullptr;
    VulkanSwapchainService* Swapchain = nullptr;
    VulkanAllocatorService* Allocator = nullptr;
    VulkanBufferService* Buffers = nullptr;
    VulkanImageService* Images = nullptr;
    VulkanSamplerCache* Samplers = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    VulkanDescriptorCache* Descriptors = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    VulkanUploadContextService* Upload = nullptr;
    VkFormat DepthFormat = VK_FORMAT_UNDEFINED;
    // The stencil aspect of that same attachment, or UNDEFINED. A feature that
    // builds its pipelines at Setup rather than per frame -- the ImGui hosts --
    // reads it from here; one building them per frame reads FrameContext.
    VkFormat StencilFormat = VK_FORMAT_UNDEFINED;
    // The engine's instrumentation bundle. The pointer is stable for the
    // renderer's life; the members flip with render.profile.mode, so cache
    // the bundle and re-read its members per frame, never the members.
    const RenderInstrumentation* Instrumentation = nullptr;
    // The one GPU owner of the authored UI's generated textures, which every
    // pass drawing authored UI resolves through.
    UiTextureResidency* UiTextures = nullptr;
    // What the frame being recorded has failed to do; passes add to it.
    RenderFrameHealth* Health = nullptr;
};

// What the Post phase leaves for the Output phase of one presentation.
struct ScenePostState
{
    // The image to present in place of the scene; UINT32_MAX when nothing replaced it.
    std::uint32_t PresentColorBindless = UINT32_MAX;
    // The output transform has already run, inside the effect chain.
    bool TransformApplied = false;
    // The outline composite's inputs, UINT32_MAX while nothing is highlighted.
    std::uint32_t OutlineMaskBindless = UINT32_MAX;
    std::uint32_t OutlineStyleBindless = UINT32_MAX;
    // Which tiles of the frame have outline work, from OutlineTilePass.
    std::uint32_t OutlineTilesBindless = UINT32_MAX;
    float OutlineMaxWidthPixels = 0.0f;
    // The view's projection rows the composite reads to keep its outline behind
    // whatever stands in front of the object (DepthTermsOf).
    std::array<float, 4> OutlineDepthTerms{};
    // Where the composite can land: the highlighted objects' bounds on screen.
    VkRect2D OutlineScissor{};
    // Set in the Post phase by a feature that will draw this frame's Screen phase.
    // Output and the application UI then draw into a target it reads.
    bool ScreenSourceWanted = false;
};

// Small dense payload handed to OnDraw(). Everything a feature needs to
// record draws for one frame lives right here -- no pointer chases into
// the Renderer or the frame service.
struct FrameContext
{
    VkCommandBuffer Cmd = VK_NULL_HANDLE;
    uint32_t FrameInFlightIndex = 0;
    VkExtent2D TargetExtent{};
    VkFormat TargetFormat = VK_FORMAT_UNDEFINED;
    VkImageView DepthView = VK_NULL_HANDLE;
    VkFormat DepthFormat = VK_FORMAT_UNDEFINED;
    // What the image behind DepthView is laid out for.
    DepthUse DepthUsage = DepthUse::Attachment;
    // The stencil aspect of the same attachment, or UNDEFINED when the depth
    // format has none. Every pipeline recording into this scope must declare
    // it: dynamic rendering requires the pipeline's attachment formats to match
    // the scope's, and "no stencil declared" against a bound stencil attachment
    // is a mismatch rather than an omission.
    VkFormat StencilFormat = VK_FORMAT_UNDEFINED;
    RenderPhase Phase = RenderPhase::MainColor;
    // The scene this presentation drew this frame, for a pass to sample after
    // the scene scope closes, and before that a copy of its opaque half in the
    // Blended phase of a frame where a feature reads it. UINT32_MAX otherwise.
    std::uint32_t SceneColorBindless = UINT32_MAX;
    VkExtent2D SceneExtent{};
    // Its depth: in the Post phase, and in the Blended phase of a frame where a feature
    // reads the scene. UINT32_MAX elsewhere, where it may be written to.
    std::uint32_t SceneDepthBindless = UINT32_MAX;
    // In the Blended phase only: what the Mirrored phase drew, on a frame that recorded it.
    std::uint32_t MirroredBindless = UINT32_MAX;
    // In the Screen phase only: what Output and the application UI drew, and the
    // presentation's image, which a feature there must write in full.
    std::uint32_t ScreenSourceBindless = UINT32_MAX;
    VkImageView TargetView = VK_NULL_HANDLE;
    // Set for the phases of a presentation's frame; null in an editor view.
    ScenePostState* ScenePost = nullptr;
    // Fence-anchored frame clock. A feature releasing a GPU resource the
    // renderer may still be reading stamps it from here and frees it once this
    // reports it retired, rather than counting frames itself.
    GpuFrameRetirement Retirement;
    // The part of the target the passes in this scope draw; an empty extent is
    // the whole target. A linked view draws only around its aperture.
    VkRect2D Scissor{};

    [[nodiscard]] AttachmentFormatKey AttachmentFormats() const
    {
        return { TargetFormat, DepthFormat, StencilFormat };
    }
};

// The scissor a pass in `frame`'s scope sets: the scope's, or the whole target.
[[nodiscard]] inline VkRect2D ScissorOf(const FrameContext& frame)
{
    if (frame.Scissor.extent.width == 0 || frame.Scissor.extent.height == 0)
        return VkRect2D{ {}, frame.TargetExtent };
    return frame.Scissor;
}

// The attachment formats the swapchain scope binds, for a pass compiling its
// pipelines at load rather than on the first frame that records them.
[[nodiscard]] FrameContext SwapchainScopeFormats(const RendererServices& services);

// The scene scope's colour attachment, in every presentation. MainColor features
// compile against this and the swapchain's depth and stencil.
inline constexpr VkFormat kSceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
// How many of the scene's pixels one of the Mirrored phase's image spans each way: MIRRORED_PIXEL_WIDTH in
// scene_reflection.glsli.
inline constexpr std::uint32_t kMirroredImageDivisor = 2;
// What a scene target holds where nothing draws, in every view of it.
inline constexpr VkClearValue kSceneClear{ .color = { { 0.05f, 0.09f, 0.12f, 1.0f } } };
[[nodiscard]] FrameContext SceneScopeFormats(const RendererServices& services);

struct RendererFrameTiming
{
    double RecordSeconds = 0.0;
    double TotalSeconds = 0.0;
};

class Renderer
{
public:
    Renderer(LoggingProvider& logging,
             VulkanDeviceService& device,
             VulkanPhysicalDeviceService& physicalDevice,
             VulkanQueueService& queues,
             VulkanFrameService& frames,
             VulkanAllocatorService& allocator,
             VulkanBufferService& buffers,
             VulkanImageService& images,
             VulkanSamplerCache& samplers,
             VulkanShaderCache& shaders,
             VulkanPipelineCache& pipelines,
             VulkanDescriptorCache& descriptors,
             GpuFrameScratch& scratch,
             VulkanUploadContextService& upload);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&&) = delete;
    Renderer& operator=(Renderer&&) = delete;

    [[nodiscard]] bool IsValid() const { return Valid; }

    // Where the host queues each extraction's generated-texture changes; every
    // pass drawing authored UI reaches the same owner through RendererServices.
    [[nodiscard]] UiTextureResidency& GetUiTextures() { return UiTextures; }

    // Take ownership of a feature, run its Setup(), and return the raw
    // pointer (or nullptr on failure). The Renderer owns the feature for its
    // lifetime; callers that need to reach it later cache this pointer, but
    // features are expected to cache their own service pointers in Setup() and
    // are driven each frame through the Renderer's internal phase buckets.
    //
    // A batch of one, committed alone: what another host has staged stays
    // staged. A named feature is checked as a staged one is -- its id must be
    // new and its dependencies registered -- and an unnamed one has no edges.
    template <typename T>
    T* AddFeature(std::unique_ptr<T> feature, const FeatureRegistration& registration = {})
    {
        static_assert(std::is_base_of_v<IRenderFeature, T>,
                      "T must derive from IRenderFeature");
        if (!Valid || !feature) return nullptr;
        return static_cast<T*>(AddFeatureImpl(std::unique_ptr<IRenderFeature>(feature.release()),
                                              registration));
    }

    // Hold a feature and its declared dependencies until CommitStagedFeatures.
    // Returns the pointer the feature will have if the batch commits, so a host
    // can wire panels and callbacks against it -- but the pointer is only good
    // once the commit returns true.
    //
    // Setup does NOT run here: it runs at commit time, in resolved order, which
    // is what lets one feature's Setup depend on another's having already run.
    template <typename T>
    T* StageFeature(std::unique_ptr<T> feature, const FeatureRegistration& registration)
    {
        static_assert(std::is_base_of_v<IRenderFeature, T>,
                      "T must derive from IRenderFeature");
        if (!Valid || !feature) return nullptr;
        return static_cast<T*>(StageFeatureImpl(
            std::unique_ptr<IRenderFeature>(feature.release()), registration));
    }

    // Resolves the staged batch and runs each Setup in dependency order. The
    // batch commits whole or not at all: a graph fault -- a duplicate id, an
    // unknown dependency, a cycle -- registers nothing, and a Setup that returns
    // false tears down, in reverse order, every member already set up. False
    // means every pointer StageFeature handed back for this batch is dead.
    [[nodiscard]] bool CommitStagedFeatures();

    // The committed features recording in `phase`, in the order they record.
    [[nodiscard]] std::vector<const IRenderFeature*> FeaturesInPhase(RenderPhase phase) const;

    // Tears down a registered feature and drops it, with the GPU drained first.
    // Legal only for a feature nothing else declares a dependency on -- removing
    // a producer out from under its consumers is refused and logged.
    //
    // For a host that must release a feature while the state it borrows is
    // still alive: an editor's render feature holds meshes and materials its
    // asset system owns, and the renderer outlives both.
    //
    // False means the feature is still registered -- unknown, not owned, or
    // refused because something depends on it -- so a caller that goes on to
    // free what the feature borrows has to know.
    [[nodiscard]] bool RemoveFeature(IRenderFeature* feature);

    // Render frame scheduler entry point: acquire -> scratch rotate -> phase
    // iterate -> transition -> submit/present. Returns structured lifecycle
    // results so RuntimeFrameLoop can keep render instability out of game time.
    RenderFrameResult DrawFrameScheduled();

    [[nodiscard]] const RendererFrameTiming& GetLastTiming() const { return LastTiming; }
    [[nodiscard]] const RenderFrameHealth& GetLastFrameHealth() const { return FrameHealth; }

    // The presentation created with the renderer: where a swapchain-phase
    // feature records unless its registration names another.
    [[nodiscard]] PresentationId PrimaryPresentation() const { return Frames.PrimaryPresentation(); }
    // Null when the window cannot be presented to.
    [[nodiscard]] PresentationId CreatePresentation(SdlWindow& window, const PresentationDesc& desc);
    // Refused while any feature records into `id`, the same rule removal
    // follows for dependents. Otherwise the presentation leaves every later
    // frame at once, its swapchain and surface retire through the frame clock,
    // and `afterRetired` runs once they are gone -- when the window may go.
    [[nodiscard]] bool DestroyPresentation(PresentationId id, std::function<void()> afterRetired);

    // Installs the engine's instrumentation bundle. Must run before any
    // AddFeature so every feature Setup sees it in RendererServices.
    void SetInstrumentation(const RenderInstrumentation* instrumentation)
    {
        Services.Instrumentation = instrumentation;
    }

    // Write a presented frame to `path` as a PNG, once this renderer has drawn
    // `atFrame` of them. False when the surface did not offer readback usage,
    // in which case nothing is armed.
    [[nodiscard]] bool CaptureFrame(std::string path, std::uint64_t atFrame);
    [[nodiscard]] bool CaptureFrame(PresentationId presentation, std::string path, std::uint64_t atFrame);

    // Frames this renderer has drawn. Monotonic and its own count: the loop
    // above it counts driven frames, which includes the ones that resized or
    // rebuilt a swapchain instead of rendering.
    [[nodiscard]] std::uint64_t GetFramesDrawn() const { return FramesDrawn; }

private:
    // The context handed to frame capture: the same command buffer and clock
    // the features saw, without the attachment fields, which describe a scope
    // that has already closed by the time the frame is copied.
    [[nodiscard]] FrameContext MakeCaptureContext(const VulkanFrame& frame,
                                                  const AcquiredPresentation& presentation) const;
    [[nodiscard]] RendererServices MakeSwapchainServices(const PresentationTarget& target) const;
    [[nodiscard]] bool WasAcquired(const VulkanFrame& frame, PresentationId id) const;

    struct BucketEntry
    {
        IRenderFeature* Feature = nullptr;
        RenderFeatureScope Scope;
    };

    Logger& Log;
    VulkanFrameService& Frames;
    RendererServices Services;
    bool Valid = false;

    std::vector<std::unique_ptr<IRenderFeature>> OwnedFeatures;
    std::vector<BucketEntry> PhaseBuckets[static_cast<size_t>(RenderPhase::Count)];
    // Parallel to OwnedFeatures: what each registered feature declared, its
    // scope resolved, which is what a removal consults to refuse orphaning a
    // consumer. Ids point at string literals owned by the host.
    std::vector<FeatureRegistration> RegisteredOrder;
    // Staged but not yet committed, with the declarations they were staged with.
    std::vector<std::unique_ptr<IRenderFeature>> StagedFeatures;
    std::vector<FeatureRegistration> StagedRegistrations;
    RendererFrameTiming LastTiming;
    RenderFrameHealth FrameHealth;
    UndrawnDecalLog UndrawnDecals;
    FrameImageCapture ImageCapture;
    UiTextureResidency UiTextures;
    PresentationId CapturePresentation;
    std::uint64_t FramesDrawn = 0;

    IRenderFeature* StageFeatureImpl(std::unique_ptr<IRenderFeature> feature,
                                     const FeatureRegistration& registration);
    IRenderFeature* AddFeatureImpl(std::unique_ptr<IRenderFeature> feature,
                                   const FeatureRegistration& registration);
    [[nodiscard]] bool CommitBatch(std::vector<std::unique_ptr<IRenderFeature>>& features,
                                   std::span<const FeatureRegistration> registrations);
    // Validates phase and scope, runs Setup(), and appends to the registered
    // features. Nullptr when the feature is refused or its Setup fails.
    IRenderFeature* SetUpAndRegister(std::unique_ptr<IRenderFeature> feature,
                                     const FeatureRegistration& registration);
    void TearDownRegisteredFrom(std::size_t first);
    void TearDownRegisteredAt(std::size_t index);
    void WaitForDeviceIdle();

    [[nodiscard]] bool HasFeatureFor(RenderPhase phase, PresentationId presentation) const;
    // What the presentation's Blended features read of the scene this frame, together.
    [[nodiscard]] SceneReads BlendedReadsOfScene(PresentationId presentation) const;
    // Records the phase's features for one presentation and times them; nothing without any.
    void RecordPresentationPhase(const FrameContext& context, RenderPhase phase, GpuScope timedAs,
                                 PresentationId presentation) const;
    // `context` with the presentation's depth laid out to be tested against and sampled.
    [[nodiscard]] FrameContext WithReadableDepth(const FrameContext& context,
                                                 const AcquiredPresentation& presentation) const;

    void RecordOffscreenPhase(const VulkanFrame& frame);
    // Leaves the frame's scene in `context` for the two phases after it.
    void RecordScenePhases(FrameContext& context, const AcquiredPresentation& presentation);
    // The blended surfaces in a scope of their own, over the opaque scene they read.
    void RecordBlendedOverScene(const FrameContext& context, const RenderTargetView& scene, SceneReads reads,
                                const AcquiredPresentation& presentation) const;
    // Outside any scope. The copy's bindless index, or UINT32_MAX when it cannot be made.
    [[nodiscard]] std::uint32_t CopySceneColor(const FrameContext& context, const RenderTargetView& scene,
                                               const AcquiredPresentation& presentation) const;
    // Outside any scope, in an image of its own, reading the scene through `reading`. Its bindless index, or
    // UINT32_MAX when there is no such image or no scene to read.
    [[nodiscard]] std::uint32_t RecordMirrored(const FrameContext& reading,
                                               const AcquiredPresentation& presentation) const;
    void RecordPostPhase(const FrameContext& context, const AcquiredPresentation& presentation);
    void RecordSwapchainPhases(const VulkanFrame& frame, const FrameContext& context,
                               const AcquiredPresentation& presentation);
};
