#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewRecorder.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewDrawPlan.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewRecords.h>
#include <render/SceneViewContent.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

class GpuFrameScratch;
class Logger;
struct RenderFrameHealth;

// What drawing `view` takes from the frame scratch, each stream rounded to its
// binding's alignment. The essential uniform need includes the worst-case
// cursor padding before the block, which the ring charges to the block's pool.
[[nodiscard]] LinkedViewScratchNeeds ScratchNeedsOf(const RenderViewFrame& view, std::size_t surfaces,
                                                    std::uint64_t uniformAlignment);

// Draws each linked view the frame chose into its own target before the scene, as
// LinkedViewDrawPlan decides and orders them: every scene content feature records
// the view's record, in the main view's order. docs/renderer/linked-views.md.
class LinkedViewRenderFeature final : public IRenderFeature
{
public:
    LinkedViewRenderFeature(LinkedViewFrame& state, RenderViewRecords& views);

    // The content a view is made of, in the order the main view draws it.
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

    // What binds a slot's composition node to its view.
    struct SlotBody
    {
        LinkedViewRenderFeature* Feature = nullptr;
        std::size_t Slot = 0;
    };

    void MeasureNeeds();
    void ShedAndCount();
    void RecordView(const RenderFrame& frame, std::size_t slot);
    void DrawContent(const FrameContext& context);
    void Publish(const LinkedViewDropReport& report);

    LinkedViewFrame& State;
    RenderViewRecords& Views;
    std::vector<ISceneViewContent*> Content;
    GpuFrameScratch* Scratch = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    RenderFrameHealth* Health = nullptr;
    Logger* Log = nullptr;
    LinkedViewRecorder Recorder;
    FrameComposition Composition;
    LinkedViewDrawPlan Plan;
    std::array<LinkedViewScratchNeeds, kMaxLinkedViews> Needs{};
    std::array<SlotBody, kMaxLinkedViews> SlotBodies{};
    std::array<FrameViewRecord, kMaxLinkedViews> Bodies{};
    // The frame and record the view being recorded draws, for DrawContent.
    const RenderFrame* Recording = nullptr;
    std::size_t DrawingRecord = kMainRenderView;
    ViewTotals Totals;
};
