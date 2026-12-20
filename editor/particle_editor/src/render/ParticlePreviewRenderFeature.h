#pragma once

#include "render/EditorWideLinePipeline.h"
#include "render/StagePicture.h"

#include <graphics/vulkan/ParticleMeshPass.h>
#include <graphics/vulkan/ParticlePass.h>
#include <render/RenderLight.h>
#include <render/extract/Camera.h>
#include <render/extract/ParticleExtraction.h>
#include <render/ui/UiDrawFrame.h>

#include <vector>

// The particle workspace's preview picture: the runtime's own ParticleMeshPass
// and ParticlePass drawing what ParticleExtractor took from the preview's
// runtime, over the preview's marks, into a picture the workspace shows.
class ParticlePreviewRenderFeature : public IRenderFeature
{
public:
    ParticlePreviewRenderFeature();

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

    // Per frame it is seen: renders at `extent` into the host image named.
    void Show(VkExtent2D extent, UiHostImageId image) { Picture.Show(extent, image); }
    // What the next frame draws, from the camera it was extracted for.
    void SetCamera(const CameraRenderData& camera) { Camera = camera; }
    [[nodiscard]] ParticleRenderFrame& Particles() { return Frame; }
    void SetMarks(std::vector<EditorLineSegment> marks) { Marks = std::move(marks); }
    // Linear; the backdrop the particles are seen against.
    void SetBackdrop(float brightness) { Backdrop = brightness; }

private:
    StagePicture Picture;
    ParticlePass Pass;
    ParticleMeshPass MeshPass;
    EditorWideLinePipeline WideLines;
    CameraRenderData Camera{};
    RenderLightSet Lights;
    ParticleRenderFrame Frame;
    std::vector<EditorLineSegment> Marks;
    float Backdrop = 0.03f;
};
