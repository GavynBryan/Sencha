#pragma once

#include <render/RenderViewFrame.h>
#include <render/feature/MeshRenderFeature.h>

// Draws what the queue's blended meshes mirror, by their shaders' mirrored stages, for the blended feature to
// read. It shares the mesh feature's pass, and declares a dependency on that feature.
class MirroredMeshRenderFeature final : public IRenderFeature
{
public:
    MirroredMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Mirrored; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;

private:
    const RenderViewFrame& View;
    MeshRenderFeature& Meshes;
    const RenderInstrumentation* Instrumentation = nullptr;
};
