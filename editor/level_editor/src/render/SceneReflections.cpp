#include "SceneReflections.h"

#include "EditorRenderEntityKey.h"
#include "SceneRenderQueueBuilder.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <graphics/vulkan/SkyGradientPass.h>
#include <physics/MovedByPhysics.h>
#include <render/CameraProjection.h>
#include <render/ReflectionVolumeComponent.h>
#include <render/feature/SkyRenderFeature.h>
#include <render/pass/MeshForwardPass.h>
#include <world/registry/Registry.h>

#include <span>
#include <utility>

SceneReflections::SceneReflections(const DrawnWith& passes, ReflectionCaptureFeature::ScratchKeptFree keptFree,
                                   std::shared_ptr<LightBindings> bindings)
    : Passes(passes)
    , Feature(Captures, std::move(keptFree), std::move(bindings))
{
    Feature.SetContent({ this });
}

bool SceneReflections::Setup(const RenderFeatureServices& services)
{
    return Feature.Setup(services);
}

void SceneReflections::Teardown()
{
    Feature.Teardown();
}

void SceneReflections::Draw(const RenderFrame& frame, const SceneShown& scene, const ReflectionCapturePace& pace)
{
    StartOverForAnotherDocument(scene.Document);
    if (std::exchange(SeenReloads, scene.AssetReloads) != scene.AssetReloads)
        Captures.Schedule.InvalidateAll();
    Captures.BeginFrame();
    Plan(scene, pace);

    LitWithPictures = scene.Queues.Lights();
    StoragePartitionSet everywhere;
    everywhere.Add(StoragePartitionId::Default());
    Planner.AppendPictured(everywhere, Captures.Schedule, ViewDrawn::AfterTheJob, LitWithPictures);

    Feature.OnDraw(frame);
}

void SceneReflections::StartOverForAnotherDocument(const EditorDocument& document)
{
    if (std::exchange(Shown, &document) == &document)
        return;
    Captures = {};
    Planner = {};
}

void SceneReflections::Plan(const SceneShown& scene, const ReflectionCapturePace& pace)
{
    StillLamps.clear();
    Parts.clear();
    ListVolumes(scene.Document);
    std::vector<const StillSurfaces*> surfaces;
    if (Planner.HasVolumes())
    {
        GatherStillLights(scene);
        const SceneRenderQueueBuilder::StillView still = scene.Queues.StillOnes();
        surfaces = { &still.Brushes, &still.Placed };
    }
    for (const StillSurfaces* some : surfaces)
        Parts.insert(Parts.end(), some->Parts().begin(), some->Parts().end());

    const auto addStill = [&](RenderViewFrame& face) {
        for (const StillSurfaces* some : surfaces)
            some->AppendInView(face.Camera, face.Queue);
    };
    Planner.Plan({ .Lights = StillLamps,
                   .Parts = Parts,
                   .Settings = scene.Queues.Lights(),
                   .Shadows = scene.Shadows,
                   .AddStill = addStill },
                 pace, Captures);
}

void SceneReflections::ListVolumes(const EditorDocument& document)
{
    Planner.ClearVolumes();
    const EditorScene& scene = document.GetScene();
    const Registry& registry = scene.GetRegistry();
    if (!registry.Components.IsRegistered<ReflectionVolumeComponent>())
        return;
    registry.Components.ForEachComponent<ReflectionVolumeComponent>(
        [&](EntityId entity, const ReflectionVolumeComponent& volume) {
            const Transform3f* transform = scene.TryGetWorldTransform(entity);
            if (transform != nullptr && scene.IsEntityEffectivelyVisible(entity))
                Planner.AddVolume(MakeRenderEntityKey(registry, entity), transform->Position, volume);
        });
}

void SceneReflections::GatherStillLights(const SceneShown& scene)
{
    const World& world = scene.Document.GetScene().GetRegistry().Components;
    for (const ForwardLightCandidate& light : scene.Queues.ShownLights())
        if (!IsMovedByPhysics(world, light.Key.Entity))
            StillLamps.push_back(light);
}

void SceneReflections::RecordView(const RenderFrame& frame, std::size_t, const RenderViewFrame& view,
                                  SceneViewDraws& draws)
{
    if (view.Lights.SkyEnabled)
        Passes.Sky.Draw(*frame.Backend, MakeInverseSkyViewProjection(view.Camera.View, view.DirectionProjection),
                        SkyGradientOf(view.Lights));
    const MeshForwardPass::DrawContext surfaces{ .Camera = view.Camera,
                                                 .Lights = view.Lights,
                                                 .Queue = view.Queue,
                                                 .Meshes = Passes.Meshes,
                                                 .Materials = Passes.Materials };
    draws.DrawCalls += Passes.Forward.DrawOpaqueThenDecals(*frame.Backend, { &surfaces, 1 }).DrawCalls;
}
