#pragma once

#include <graphics/RenderExtent.h>
#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewFrame.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

struct LinkedViewTarget
{
    RenderTargetId Id{};
    RenderExtent Extent{};
    std::uint32_t Bindless = kNoLinkedViewTarget;
};

// The scope a linked view records in: its target in exactly the main scene scope's
// formats, so every pipeline compiled for the scene serves it, opened and cleared over
// `scissor` alone, so the clear costs what the view draws.
[[nodiscard]] RenderScopeDesc MakeLinkedViewScopeDesc(const RenderTargetView& target, const FrameContext& sceneFormats,
                                                      const PixelRect& scissor);
// What the passes inside `scope`, opened from `desc`, draw with: the whole target's
// extent, so the view lines up with the screen, and the scope's area as their scissor.
[[nodiscard]] FrameContext MakeLinkedViewPassContext(const FrameContext& scope, const RenderScopeDesc& desc,
                                                     VkExtent2D targetExtent);

// The backend half of the linked views: one scene-format target per view slot,
// written and sampled within the frame, and the scope a view records into.
// What a view draws is the caller's. docs/renderer/linked-views.md, "Targets".
class LinkedViewRecorder
{
public:
    void Setup(const RendererServices& services);
    void Teardown();

    // Selects this frame's slots. Once per frame, before any Acquire.
    void BeginFrame(std::uint32_t frameInFlightIndex);

    // The slot's target at `extent` this frame, built if it is new or resized.
    // Nullopt when it cannot be made.
    [[nodiscard]] std::optional<LinkedViewTarget> Acquire(std::size_t slot, RenderExtent extent);
    // A slot no view drew into this frame. Its images go once the store's quiet
    // interval passes, so a view that flickers out does not rebuild its target.
    void NoteQuiet(std::size_t slot);

    // Opens the acquired slot's scope scissored to `scissor`, records `draw`
    // inside it, and leaves the colour readable for the composite.
    void Record(const FrameContext& frame, std::size_t slot, const PixelRect& scissor,
                const std::function<void(const FrameContext&)>& draw);

    [[nodiscard]] std::size_t ResidentTargets() const;
    // Colour and depth bytes one target of `extent` holds.
    [[nodiscard]] std::uint64_t TargetBytes(RenderExtent extent) const;

private:
    RendererServices Services{};
    FrameContext SceneFormats{};
    RenderTargetStore Targets;
    std::array<RenderTargetId, kMaxLinkedViews> Ids{};
    std::array<QuietInterval, kMaxLinkedViews> Quiet{};
    std::array<std::optional<RenderTargetView>, kMaxLinkedViews> Acquired{};
};
