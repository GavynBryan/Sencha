#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>
#include <render/pass/MeshForwardPass.h>
#include <render/ProbeVolumeSet.h>
#include <render/SkinnedPoseFrameData.h>

#include <memory>

struct RenderFrameHealth;

// Adds one pass's draws to the frame's counters, when they are being kept.
void CountMeshDraws(const RenderInstrumentation* instrumentation, const MeshForwardPass::DrawStats& drawn);

//=============================================================================
// MeshRenderFeature
//
// IRenderFeature that draws all opaque meshes and decals in the RenderQueue using the
// mesh_forward shader. Runs in RenderPhase::MainColor; BlendedMeshRenderFeature
// draws the rest of the queue through it. A thin wrapper that
// holds the game's queue/caches/camera and drives a MeshForwardPass; the draw
// itself lives in the pass so the editor can reuse it. The lighting bindings
// are shared with the ShadowRenderFeature that renders the shadow targets; that
// feature's Setup must run first so the descriptor set layout exists.
//=============================================================================
class MeshRenderFeature : public IRenderFeature, public ISceneViewContent
{
public:
    // `skinnedPoses` carries the frame's posed skinned geometry (produced by
    // SkinnedPoseRenderFeature in the Offscreen phase). Null draws skinned
    // items at rest.
    //
    // `probes` is the residency this feature's pass samples through binding 2.
    // The feature drives its frame clock because reclaiming a probe slot has
    // to happen against the frames that actually submitted, and the render
    // phase is the only place that number is current -- see
    // ProbeVolumeSet::BeginFrame. Null for a host with no probe residency.
    //
    // `ripples` is the frame's rings on fluids. Null for a host that shows none.
    MeshRenderFeature(const RenderViewFrame& view,
                      StaticMeshCache& meshes,
                      MaterialCache& materials,
                      std::shared_ptr<LightBindings> bindings,
                      const SkinnedMeshCache* skinnedMeshes = nullptr,
                      std::shared_ptr<const SkinnedPoseFrameData> skinnedPoses = nullptr,
                      ProbeVolumeSet* probes = nullptr,
                      const FluidRippleMap* ripples = nullptr);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

    // The view's blended meshes, for BlendedMeshRenderFeature.
    MeshForwardPass::DrawStats DrawBlended(const RenderFrame& frame, const RenderViewFrame& view);
    [[nodiscard]] SceneReads BlendedReadsOfScene(const RenderViewFrame& view) const;

    // For the outline feature, which draws through the same pass and pipeline
    // layout. Good once this feature is set up.
    [[nodiscard]] MeshForwardPass& ForwardPass() { return Pass; }

private:
    [[nodiscard]] MeshForwardPass::DrawContext ContextOf(const RenderViewFrame& view);
    // The frame's, linked views included: those record before this feature draws.
    void ReportDroppedDecals();

    const RenderViewFrame& View;
    StaticMeshCache* Meshes = nullptr;
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    MaterialCache* Materials = nullptr;
    std::shared_ptr<LightBindings> Bindings;
    std::shared_ptr<const SkinnedPoseFrameData> SkinnedPoses;
    ProbeVolumeSet* Probes = nullptr;
    const FluidRippleMap* Ripples = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    const RenderFrameHealth* Health = nullptr;
    Logger* Log = nullptr;
    RepeatedFailureLog DroppedDecals;
    MeshForwardPass Pass;
};
