#pragma once

#include <render/RenderViewFrame.h>
#include <render/feature/MeshRenderFeature.h>

// Adds to the queue's polished opaque meshes what they mirror on screen, before anything blends over them.
// It shares the mesh feature's pass, and declares a dependency on that feature.
class PolishedMeshRenderFeature final : public IRenderFeature
{
public:
    PolishedMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Blended; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    [[nodiscard]] SceneReads ReadsOfScene() const override;
    void OnDraw(const RenderFrame& frame) override;

private:
    const RenderViewFrame& View;
    MeshRenderFeature& Meshes;
    const RenderInstrumentation* Instrumentation = nullptr;
};
