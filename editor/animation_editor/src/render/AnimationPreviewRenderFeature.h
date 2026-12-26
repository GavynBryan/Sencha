#pragma once

#include "AnimationPreviewScene.h"
#include "render/EditorFillPipeline.h"
#include "render/EditorWideLinePipeline.h"
#include "render/StagePicture.h"
#include "viewport/OrbitCamera.h"

#include <render/ui/UiDrawFrame.h>

#include <vector>

#include <render/feature/SkinnedPoseRenderFeature.h>
#include <render/pass/MeshForwardPass.h>

struct RuntimeAssets;

class AnimationPreviewRenderFeature : public IRenderFeature
{
public:
    AnimationPreviewRenderFeature(RuntimeAssets& assets, AnimationPreviewScene& scene);
    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    // Per frame it is seen: renders at `extent` into the host image named.
    void Show(VkExtent2D extent, UiHostImageId image);
    // Drawn over the pose, through it rather than behind it; the strokes over the fills.
    void SetFills(std::vector<ColoredVertex> fills) { Fills = std::move(fills); }
    void SetStrokes(std::vector<EditorLineSegment> strokes) { Strokes = std::move(strokes); }
    void Orbit(float yaw, float pitch);
    void Zoom(float delta);
    // False while there is nothing to frame.
    bool FrameSubject();
    [[nodiscard]] CameraRenderData ViewCamera(float aspect) const { return Camera.BuildRenderData(aspect); }

private:
    void Record(const FrameContext& rendering, const CameraRenderData& camera);

    RuntimeAssets& Assets;
    AnimationPreviewScene& Scene;
    SkinnedPoseRenderFeature Skinning;
    StagePicture Picture;
    EditorFillPipeline FillPipeline;
    EditorWideLinePipeline WideLines;
    std::vector<ColoredVertex> Fills;
    std::vector<EditorLineSegment> Strokes;
    LightBindings Lighting;
    MeshForwardPass Forward;
    RenderLightSet Lights;
    RendererServices Services{};
    OrbitCamera Camera;
    float Radius = 1.0f;
};
