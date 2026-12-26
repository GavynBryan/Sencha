#pragma once

#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>
#include <render/feature/MeshRenderFeature.h>

// Of what a view's surfaces would read of the scene, what its tunables and its projection let them.
[[nodiscard]] SceneReads AllowedSceneReads(SceneReads wanted, const RenderViewFrame& view);

// Draws the queue's blended meshes back to front, over every opaque surface of the view.
// It shares the mesh feature's pass, and declares a dependency on that feature.
class BlendedMeshRenderFeature final : public IRenderFeature, public ISceneViewContent
{
public:
    BlendedMeshRenderFeature(const RenderViewFrame& view, MeshRenderFeature& meshes);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Blended; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    [[nodiscard]] SceneReads ReadsOfScene() const override;
    void OnDraw(const RenderFrame& frame) override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    const RenderViewFrame& View;
    MeshRenderFeature& Meshes;
    const RenderInstrumentation* Instrumentation = nullptr;
};
