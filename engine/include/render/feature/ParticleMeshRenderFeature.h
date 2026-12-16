#pragma once

#include <graphics/vulkan/ParticleMeshPass.h>
#include <render/RenderViewFrame.h>
#include <render/SceneViewContent.h>

// Draws a view's mesh particles in the scene, opaque, before the meshes'
// blended surfaces, so a particle behind glass is seen through it
// (docs/renderer/particles.md, "Mesh particles").
class ParticleMeshRenderFeature : public IRenderFeature, public ISceneViewContent
{
public:
    explicit ParticleMeshRenderFeature(const RenderViewFrame& view);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::MainColor; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

private:
    [[nodiscard]] static bool HasWork(const RenderViewFrame& view);
    [[nodiscard]] ParticleMeshDrawResult Draw(const RenderFrame& frame, const RenderViewFrame& view);

    const RenderViewFrame& View;
    const RenderInstrumentation* Instrumentation = nullptr;
    ParticleMeshPass Pass;
};
