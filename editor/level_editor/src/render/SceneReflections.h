#pragma once

#include <graphics/FrameScratchRing.h>
#include <render/ReflectionCaptureFrame.h>
#include <render/RenderLight.h>
#include <render/SceneViewContent.h>
#include <render/extract/ReflectionCapturePlanner.h>
#include <render/feature/ReflectionCaptureFeature.h>

#include <cstdint>
#include <memory>
#include <vector>

class EditorDocument;
class LightBindings;
class MaterialCache;
class MeshForwardPass;
class SceneRenderQueueBuilder;
class ShadowResidency;
class SkyGradientPass;
class StaticMeshCache;

// Pictures the rooms of the scene being edited as the game does while it runs, and lights the views that show the
// game's look with them. docs/renderer/reflections.md, "In Kyusu's viewports".
class SceneReflections final : private ISceneViewContent
{
public:
    // What a picture is drawn with. All of it outlives this.
    struct DrawnWith
    {
        SkyGradientPass& Sky;
        MeshForwardPass& Forward;
        StaticMeshCache& Meshes;
        MaterialCache& Materials;
    };
    SceneReflections(const DrawnWith& passes, std::shared_ptr<LightBindings> bindings);

    [[nodiscard]] bool Setup(const RenderFeatureServices& services);
    void Teardown();

    struct SceneShown
    {
        const EditorDocument& Document;
        // Built from it this frame, its lights chosen and their shadow slots given out.
        SceneRenderQueueBuilder& Queues;
        const ShadowResidency& Shadows;
        // AssetSystem::ReloadCount.
        std::uint64_t AssetReloads = 0;
    };
    // `keptFree` is what the frame's views take of its scratch once the pictures are drawn.
    void Draw(const RenderFrame& frame, const SceneShown& scene, const ReflectionCapturePace& pace,
              const ScratchNeed& keptFree);

    // The scene's lights as of the last Draw, with the rooms pictured by then.
    [[nodiscard]] const RenderLightSet& Lights() const { return LitWithPictures; }

private:
    void ListVolumes(const EditorDocument& document);
    void GatherStillLights(const SceneShown& scene);
    void Plan(const SceneShown& scene, const ReflectionCapturePace& pace);
    void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                    SceneViewDraws& draws) override;

    DrawnWith Passes;
    ReflectionCaptureFrame Captures;
    ReflectionCapturePlanner Planner;
    ScratchNeed KeptFree{};
    ReflectionCaptureFeature Feature;
    std::vector<ForwardLightCandidate> StillOnes;
    std::vector<ReflectedPart> Parts;
    RenderLightSet LitWithPictures;
    std::uint64_t SeenReloads = 0;
};
