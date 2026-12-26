#include "AnimationPreviewRenderFeature.h"

#include <assets/runtime/RuntimeAssets.h>
#include <render/CameraProjection.h>

#include <algorithm>
#include <cmath>

namespace
{
// The preview poses one character, however many sections it has.
constexpr SkinnedPoseBudget kPreviewPoseBudget{ 16, 1024 * 1024 };
}

AnimationPreviewRenderFeature::AnimationPreviewRenderFeature(
    RuntimeAssets& assets, AnimationPreviewScene& scene)
    : Assets(assets), Scene(scene), Skinning(scene.Poses, *assets.SkinnedMeshes, kPreviewPoseBudget)
{
}

bool AnimationPreviewRenderFeature::Setup(const RenderFeatureServices& services)
{
    Services = *services.Backend;
    Picture.Setup(Services, "animation_preview");
    if (!Lighting.Setup(Services) || !Skinning.Setup(services))
        return false;
    Forward.Setup(Services, Lighting);
    FillPipeline.Setup(Services);
    WideLines.Setup(Services);
    Forward.SetSkinnedPoses(Scene.Poses.get());
    return true;
}

void AnimationPreviewRenderFeature::Teardown()
{
    WideLines.Teardown();
    FillPipeline.Teardown();
    Forward.Teardown();
    Skinning.Teardown();
    Lighting.Teardown();
    Picture.Teardown();
}

void AnimationPreviewRenderFeature::Show(VkExtent2D extent, UiHostImageId image)
{
    Picture.Show(extent, image);
}

void AnimationPreviewRenderFeature::Orbit(float yaw, float pitch)
{
    Camera.Orbit(yaw, pitch);
}

void AnimationPreviewRenderFeature::Zoom(float delta)
{
    Camera.Zoom(delta);
}

bool AnimationPreviewRenderFeature::FrameSubject()
{
    if (!Scene.Bounds.IsValid())
        return false;
    Radius = std::max(0.01f, Scene.Bounds.HalfExtent().Magnitude());
    Camera.Frame(Scene.Bounds.Center(), Radius);
    return true;
}

void AnimationPreviewRenderFeature::OnDraw(const RenderFrame& renderFrame)
{
    const FrameContext& frame = *renderFrame.Backend;
    const std::optional<RenderTargetView> target = Picture.Begin(frame);
    if (!target)
        return;
    // Dispatch before opening dynamic rendering, using the runtime pose pass.
    Skinning.OnDraw(renderFrame);
    const float aspect = static_cast<float>(target->Extent.width) / static_cast<float>(target->Extent.height);
    const CameraRenderData camera = Camera.BuildRenderData(aspect);
    Picture.Draw(frame, *target, { { 0.025f, 0.03f, 0.045f, 1.0f } },
                 [&](const FrameContext& rendering) { Record(rendering, camera); },
                 [&](const FrameContext& rendering) {
                     const Rect2d region(0.0f, 0.0f, static_cast<float>(target->Extent.width),
                                         static_cast<float>(target->Extent.height));
                     FillPipeline.Submit(rendering, region, camera, Fills, /*onTop*/ true);
                     WideLines.Submit(rendering, region, camera, Strokes, /*onTop*/ true, "AnimationPreview.strokes");
                 });
}

void AnimationPreviewRenderFeature::Record(const FrameContext& rendering, const CameraRenderData& camera)
{
    const Vec3d eye = camera.Position;
    Lights.Reset();
    PointLightComponent light;
    light.Intensity = 8.0f * Radius * Radius;
    light.Range = Radius * 30.0f;
    Lights.AddPoint(eye + Vec3d(0.0f, Radius, 0.0f), light);
    const MeshForwardPass::DrawContext scene{ .Camera = camera, .Lights = Lights, .Queue = Scene.Queue,
                                              .Meshes = *Assets.StaticMeshes, .Materials = Assets.Materials,
                                              .SkinnedMeshes = Assets.SkinnedMeshes.get() };
    Forward.Draw(rendering, { &scene, 1 });
}
