#pragma once

#include <graphics/FramesInFlight.h>
#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanImageService.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

//=============================================================================
// RenderTargetStore
//
// Offscreen colour (+ depth) targets, sized on request, one set per frame in
// flight unless a target is consumed within the frame. Images are destroyed through the image service's deletion queue and
// bindless indices through the descriptor cache's retirement gate, so the
// store holds no retirement clock of its own.
//
// This is the editor's ViewportTargetCache generalised and moved down. That
// cache is already shared by the level editor's viewports and the material preview,
// but it lives in editor/common, is keyed by a ViewportId, hardcodes one
// descriptor, and knows about ImGui -- so the engine has no offscreen-target
// story at all, and a game-side second view has nowhere to render. Split
// screen, weapon scopes, render-to-texture, and cubemap capture all need one.
//
// Targets are per frame in flight because frames overlap on the GPU: a frame
// still sampling slot N's image must not be racing frame N+1's render into it.
// The slot comes from the engine's frames-in-flight authority rather than a
// local guess -- a private bound smaller than the configured count used to fold
// every frame onto slot 0, so the UI sampled the target the next frame was
// rendering into.
//
// The store remembers what last touched each colour image, and only a
// RenderTargetSession reads or commits it, by generation-checked id. What stays
// with the caller is any binding a specific reader needs -- ImGui descriptor
// sets in particular, which is an editor concern and must not reach the engine.
//=============================================================================

// How a target will be read once it has been rendered into. This is the axis
// that decides image usage and whether the store maintains a bindless index.
enum class RenderTargetRead : std::uint8_t
{
    // Attachment only; nothing samples it.
    None,
    // Sampled, but the reader binds it itself. ImGui-displayed viewport
    // targets are this: the editor owns the descriptor set.
    Sampled,
    // Sampled through the bindless set, with the index maintained here.
    Bindless,
};

// How many images a target needs across overlapping frames.
enum class RenderTargetLifetime : std::uint8_t
{
    // A slot per frame in flight, for a reader that samples an earlier frame's
    // image while the next renders.
    PerFrameInFlight,
    // One image, written and sampled inside one frame's command buffer, so queue
    // order and barriers keep frames apart. Docs: docs/renderer/resources.md.
    WithinFrame,
};

struct RenderTargetDesc
{
    VkExtent2D Extent{};
    VkFormat ColorFormat = VK_FORMAT_UNDEFINED;
    // VK_FORMAT_UNDEFINED for a colour-only target.
    VkFormat DepthFormat = VK_FORMAT_UNDEFINED;
    RenderTargetRead Read = RenderTargetRead::None;
    // Sampler for the bindless registration; ignored otherwise.
    VkSampler Sampler = VK_NULL_HANDLE;
    // Set to sample the depth through the bindless set too, while it is laid out read-only.
    VkSampler DepthSampler = VK_NULL_HANDLE;
    const char* DebugName = nullptr;
    RenderTargetLifetime Lifetime = RenderTargetLifetime::PerFrameInFlight;
    // VK_IMAGE_USAGE_TRANSFER_SRC_BIT for a target CopyColor copies from, _DST_BIT for one it copies into.
    VkImageUsageFlags Transfers = 0;
    // The shader stages that sample it, which is how far the next of them waits for it to be drawn.
    VkPipelineStageFlags2 Readers = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;

    [[nodiscard]] friend bool operator==(const RenderTargetDesc&,
                                         const RenderTargetDesc&) = default;
};

// When to release a target that went unused: after a quiet interval, so a brief gap,
// such as moving between highlighted objects, does not reallocate it.
struct QuietInterval
{
    static constexpr std::uint32_t kFrames = 120;
    std::uint32_t Frames = 0;

    void NoteUsed() { Frames = 0; }
    // True on the one frame the interval runs out.
    [[nodiscard]] bool NoteQuiet() { return ++Frames == kFrames; }
};

class RenderTargetStore;

// One frame's worth of a target, as values valid until that frame retires. What
// last touched the colour image stays in the store, reached through `Id`.
struct RenderTargetView
{
    RenderTargetStore* Store = nullptr;
    RenderTargetId Id;
    VkImage ColorImage = VK_NULL_HANDLE;
    VkImageView ColorView = VK_NULL_HANDLE;
    VkImage DepthImage = VK_NULL_HANDLE;
    VkImageView DepthView = VK_NULL_HANDLE;
    VkFormat DepthFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D Extent{};
    RenderTargetLifetime Lifetime = RenderTargetLifetime::PerFrameInFlight;
    VkPipelineStageFlags2 Readers = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    // UINT32_MAX unless the descriptor asked for Bindless.
    std::uint32_t BindlessIndex = UINT32_MAX;
    // UINT32_MAX unless the descriptor gave a DepthSampler.
    std::uint32_t DepthBindlessIndex = UINT32_MAX;
};

// -- Policy, split out so it is testable without a device --------------------

// Which slot a frame renders into. Never slot 0 on a bad index: that is the
// slot most likely to still be in flight, which is what made the old fold
// corrupt rather than degrade.
[[nodiscard]] constexpr std::uint32_t ResolveTargetSlot(std::uint32_t frameInFlightIndex,
                                                        std::uint32_t slotCount,
                                                        RenderTargetLifetime lifetime = RenderTargetLifetime::PerFrameInFlight)
{
    if (slotCount == 0 || lifetime == RenderTargetLifetime::WithinFrame)
        return 0;
    return frameInFlightIndex < slotCount ? frameInFlightIndex : slotCount - 1;
}

// Whether a slot built for `built` can serve `wanted`. Extent and formats are
// baked into the images, so any difference is a recreate; a zero extent is not
// renderable at all.
[[nodiscard]] constexpr bool TargetSlotNeedsRebuild(const RenderTargetDesc& built,
                                                    const RenderTargetDesc& wanted,
                                                    bool hasImages)
{
    if (wanted.Extent.width == 0 || wanted.Extent.height == 0)
        return false; // nothing to build; Acquire reports it as unavailable
    if (!hasImages)
        return true;
    return built.Extent.width != wanted.Extent.width
        || built.Extent.height != wanted.Extent.height
        || built.ColorFormat != wanted.ColorFormat
        || built.DepthFormat != wanted.DepthFormat
        || built.DepthSampler != wanted.DepthSampler
        || built.Read != wanted.Read
        || built.Lifetime != wanted.Lifetime
        || built.Transfers != wanted.Transfers;
}

class RenderTargetStore
{
public:
    void Setup(const RendererServices& services);
    void Teardown();
    // Releases every target through the image service's deletion queue without
    // waiting, for an owner that goes away while frames still retire.
    void Release();

    // Selects this frame's slot. Call once per frame, before any Acquire.
    void BeginFrame(std::uint32_t frameInFlightIndex);

    [[nodiscard]] RenderTargetId Create(const RenderTargetDesc& desc);
    void Destroy(RenderTargetId id);
    // Releases the images and keeps the target; the next Acquire rebuilds them.
    void Evict(RenderTargetId id);

    // Requests a size for subsequent frames. A change takes effect the next
    // time the affected slot is acquired, so a resize costs one recreate per
    // slot rather than one per frame.
    void SetExtent(RenderTargetId id, VkExtent2D extent);

    // This frame's images, building them if the descriptor changed. nullopt
    // when the id is stale, the extent is still zero, or creation failed.
    [[nodiscard]] std::optional<RenderTargetView> Acquire(RenderTargetId id);

    // Whether this frame's images already exist; never builds them.
    [[nodiscard]] bool HoldsImages(RenderTargetId id) const;

    // What last touched this frame's colour image; nullopt for a stale id.
    [[nodiscard]] std::optional<RenderTargetAccess> ColorAccessOf(RenderTargetId id) const;
    // Ignored for a stale id, so a session that outlived its target writes nothing.
    void CommitColorAccess(RenderTargetId id, const RenderTargetAccess& access);
    // Whether this frame's colour image was rendered and left sampleable.
    [[nodiscard]] bool HoldsReadableColor(RenderTargetId id) const;

    [[nodiscard]] std::size_t ResidentCount() const;

private:
    struct Slot
    {
        ImageHandle Color;
        ImageHandle Depth;
        BindlessImageIndex Bindless;
        BindlessImageIndex DepthBindless;
        RenderTargetAccess ColorAccess;
        // The descriptor these images were built for.
        RenderTargetDesc Built;
    };

    struct Target
    {
        RenderTargetDesc Desc;
        std::array<Slot, kMaxFramesInFlight> Slots{};
        std::uint32_t Generation = 0;
        bool Alive = false;
    };

    [[nodiscard]] Target* Resolve(RenderTargetId id);
    [[nodiscard]] const Target* Resolve(RenderTargetId id) const;
    [[nodiscard]] std::uint32_t CurrentSlotIndexOf(const Target& target) const;
    [[nodiscard]] RenderTargetView ViewOf(RenderTargetId id, const Slot& slot);
    void BuildSlot(Slot& slot, const RenderTargetDesc& desc);
    [[nodiscard]] ImageHandle BuildDepth(const RenderTargetDesc& desc);
    // The slot's images where the bindless set can read them, each if its descriptor asks.
    [[nodiscard]] bool RegisterReads(Slot& slot, const RenderTargetDesc& desc);
    void Unregister(BindlessImageIndex& index);
    void ReleaseSlot(Slot& slot);

    RendererServices Services{};
    // Index 0 is the reserved null slot, matching every other handle pool.
    std::vector<Target> Targets{ Target{} };
    std::vector<std::uint32_t> FreeList;
    std::uint32_t CurrentSlot = 0;
};
