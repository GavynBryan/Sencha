#pragma once

#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>
#include <render/pass/MeshForwardPass.h>
#include <render/ProbeVolumeSet.h>
#include <render/SkinnedPoseFrameData.h>

#include <memory>

// Adds one pass's draws to the frame's counters, when they are being kept.
void CountMeshDraws(const RenderInstrumentation* instrumentation, const MeshForwardPass::DrawStats& drawn);

// Draws the opaque meshes and decals of the game's queue through a MeshForwardPass, which the
// editor drives too; BlendedMeshRenderFeature draws the rest through it. ShadowRenderFeature's
// Setup must run first, so the lighting bindings' descriptor set layout exists.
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
    // `ripples` is the frame's rings on fluids, `marks` the slots marks draw from.
    // Null for a host that shows none.
    MeshRenderFeature(const RenderViewFrame& view,
                      StaticMeshCache& meshes,
                      MaterialCache& materials,
                      std::shared_ptr<LightBindings> bindings,
                      const SkinnedMeshCache* skinnedMeshes = nullptr,
                      std::shared_ptr<const SkinnedPoseFrameData> skinnedPoses = nullptr,
                      ProbeVolumeSet* probes = nullptr,
                      const FluidRippleMap* ripples = nullptr,
                      const DecalMarkBuffers* marks = nullptr);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

    // The view's blended meshes, for BlendedMeshRenderFeature.
    MeshForwardPass::DrawStats DrawBlended(const RenderFrame& frame, const RenderViewFrame& view);
    // And what they mirror, for MirroredMeshRenderFeature.
    MeshForwardPass::DrawStats DrawMirrored(const RenderFrame& frame, const RenderViewFrame& view);
    [[nodiscard]] SceneReads BlendedReadsOfScene(const RenderViewFrame& view) const;
    // What the view's polished meshes mirror on screen, for PolishedMeshRenderFeature.
    MeshForwardPass::DrawStats DrawPolished(const RenderFrame& frame, const RenderViewFrame& view);
    [[nodiscard]] SceneReads PolishedReadsOfScene(const RenderViewFrame& view) const;

    // For the outline feature, which draws through the same pass and pipeline
    // layout. Good once this feature is set up.
    [[nodiscard]] MeshForwardPass& ForwardPass() { return Pass; }

private:
    [[nodiscard]] MeshForwardPass::DrawContext ContextOf(const RenderViewFrame& view);

    const RenderViewFrame& View;
    StaticMeshCache* Meshes = nullptr;
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    MaterialCache* Materials = nullptr;
    std::shared_ptr<LightBindings> Bindings;
    std::shared_ptr<const SkinnedPoseFrameData> SkinnedPoses;
    ProbeVolumeSet* Probes = nullptr;
    const FluidRippleMap* Ripples = nullptr;
    const DecalMarkBuffers* Marks = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    MeshForwardPass Pass;
};
