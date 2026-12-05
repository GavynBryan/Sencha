#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/LinkedViewRecorder.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewFrame.h>
#include <render/feature/MeshRenderFeature.h>

#include <cstdint>
#include <span>
#include <vector>

class Logger;
class MaterialCache;
class SkinnedMeshCache;
class StaticMeshCache;

// Draws each linked view the frame chose into its own target before the scene:
// sky, mesh particles, the apertures it meets, opaque and blended meshes through
// the main view's forward pass, then particles, all with the view's camera.
// Declares the views through a FrameComposition; shadow and pose are ready
// because the feature depends on theirs. docs/renderer/linked-views.md.
class LinkedViewRenderFeature final : public IRenderFeature
{
public:
    LinkedViewRenderFeature(LinkedViewFrame& state, std::span<RenderViewFrame> views, MeshRenderFeature& mesh,
                            StaticMeshCache& meshes, MaterialCache& materials, const SkinnedMeshCache* skinnedMeshes);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    // What the views drawn this frame added up to.
    struct ViewTotals
    {
        std::uint32_t QueueItems = 0;
        std::uint32_t DrawCalls = 0;
        std::uint32_t FlatSurfaces = 0;
        std::uint64_t TargetPixels = 0;
        std::uint64_t TargetBytes = 0;
    };

    void RecordView(const RenderFrame& frame, const FrameView& view);
    void DrawViewMeshes(const FrameContext& context);
    void Publish(const LinkedViewDropReport& report);

    LinkedViewFrame& State;
    std::span<RenderViewFrame> Views;
    MeshRenderFeature& Mesh;
    StaticMeshCache& Meshes;
    MaterialCache& Materials;
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    Logger* Log = nullptr;
    LinkedViewRecorder Recorder;
    FrameComposition Composition;
    std::vector<LinkedViewSurfaceInstance> Surfaces;
    // The record the view being recorded draws, for DrawViewMeshes.
    const RenderViewFrame* Drawing = nullptr;
    ViewTotals Totals;
};
