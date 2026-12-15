#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewRecorder.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

class GpuFrameScratch;
class Logger;

// What drawing `view` takes from the frame scratch, each stream rounded to its
// binding's alignment. The essential uniform need includes the worst-case
// cursor padding before the block, which the ring charges to the block's pool.
[[nodiscard]] LinkedViewScratchNeeds ScratchNeedsOf(const RenderViewFrame& view, std::size_t surfaces,
                                                    std::uint64_t uniformAlignment);

// Draws each linked view the frame chose into its own target before the scene,
// declared through a FrameComposition in which a view waits on the views seen in
// it: every scene content feature records the view's record, in the main view's
// order. docs/renderer/linked-views.md.
class LinkedViewRenderFeature final : public IRenderFeature
{
public:
    LinkedViewRenderFeature(LinkedViewFrame& state, std::span<RenderViewFrame> views);

    // The content a view is made of, in the main view's resolved MainColor order.
    void SetContent(std::vector<ISceneViewContent*> content) { Content = std::move(content); }

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    struct ViewTotals
    {
        SceneViewDraws Draws;
        std::uint32_t ParticlesDropped = 0;
        std::uint64_t TargetPixels = 0;
        std::uint64_t DrawnPixels = 0;
        std::uint64_t TargetBytes = 0;
    };

    void Admit();
    void Decide(std::size_t slot);
    void Declare(std::size_t slot);
    void RecordView(const RenderFrame& frame, const FrameView& view);
    void DrawContent(const FrameContext& context);
    void Publish(const LinkedViewDropReport& report);

    LinkedViewFrame& State;
    std::span<RenderViewFrame> Views;
    std::vector<ISceneViewContent*> Content;
    GpuFrameScratch* Scratch = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    Logger* Log = nullptr;
    LinkedViewRecorder Recorder;
    FrameComposition Composition;
    std::array<LinkedViewScratchNeeds, kMaxLinkedViews> Needs{};
    std::array<std::size_t, kMaxLinkedViews> ParentSlots{};
    std::array<LinkedViewAdmission, kMaxLinkedViews> Admissions{};
    std::array<LinkedViewTarget, kMaxLinkedViews> Targets{};
    // The point each slot's view publishes once recorded, for the view it is seen in to wait on.
    std::array<DependencyPointId, kMaxLinkedViews> Recorded{};
    // The frame and record the view being recorded draws, for DrawContent.
    const RenderFrame* Recording = nullptr;
    const RenderViewFrame* Drawing = nullptr;
    ViewTotals Totals;
};
