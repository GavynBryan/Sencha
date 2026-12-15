#include <render/extract/RenderViewExtraction.h>

#include <render/LinkedViewCamera.h>
#include <render/ProbeVolumeSet.h>

#include <array>
#include <cstdint>

RenderViewExtraction::RenderViewExtraction(Logger* log)
    : Meshes(log)
{
}

void RenderViewExtraction::ExtractQueue(const World& world, const StoragePartitionSet& partitions,
                                        const RenderExtractCaches& caches, double interpolationAlpha,
                                        RenderViewFrame& view, SkinnedPoseFrameData* poses, OutlineFrame* outlines,
                                        const StraddlingMeshTable* straddling)
{
    Meshes.Extract(world, partitions, caches, view.Camera, view.Queue, interpolationAlpha, poses, outlines,
                   straddling);
    view.Queue.SortOpaque();
}

void RenderViewExtraction::ExtractLights(const World& world, const StoragePartitionSet& partitions,
                                         RenderViewFrame& view, ProbeVolumeSet* probes)
{
    Lights.Extract(world, partitions, view.Camera, view.Lights, view.SpotShadowRequests, view.PointShadowRequests,
                   &view.LightCounts);
    if (probes != nullptr)
        probes->AppendActive(partitions, view.Lights);
}

void RenderViewExtraction::ExtractParticles(const ParticleRuntime& runtime, RenderViewFrame& view,
                                            std::uint32_t budget, const TextureCache* textures,
                                            const ParticleMeshSource& meshes, JobSystem* jobs)
{
    Particles.Extract(runtime, view.Camera, textures, budget, view.Particles, meshes, jobs);
}

std::size_t RenderViewExtraction::EndWithoutLinkedViews(LinkedViewFrame& state)
{
    state.BeginFrame();
    return 1;
}

std::size_t RenderViewExtraction::ExtractLinkedViews(const LinkedViewExtractInputs& inputs,
                                                     std::span<RenderViewFrame> views, LinkedViewFrame& state,
                                                     SkinnedPoseFrameData* poses)
{
    if (inputs.Active.empty() && inputs.Waiting.empty())
        return EndWithoutLinkedViews(state);
    state.BeginFrame();

    RenderViewFrame& main = views[kMainRenderView];
    main.ClampsSurfaceDepth = true;
    state.SetTargetExtent(LinkedViewTargetExtent(inputs.Extent, inputs.Scale));
    Selection.Select(inputs.Active, inputs.Waiting, main.Camera, inputs.Settings, state.HeldLastFrame());
    state.NoteRequests(LinkedViewRequestCounts{
        .Requested = static_cast<std::uint32_t>(Selection.Requests().size()),
        .OverCap = static_cast<std::uint32_t>(Selection.OverCap().size()),
        .DepthLimited = Selection.DepthLimitedCount(),
        .BelowArea = Selection.BelowAreaCount(),
    });

    // The record each eye of the selection was extracted into: the main eye's, then each
    // chosen view's, or none when it was not, and nothing it sees is drawn.
    constexpr std::size_t kNoRecord = SIZE_MAX;
    std::array<std::size_t, 1 + kMaxLinkedViews> recordOf;
    recordOf.fill(kNoRecord);
    recordOf[kMainEye] = kMainRenderView;

    std::size_t active = 1;
    const std::span<const LinkedViewRequest> chosen = Selection.Chosen();
    for (std::size_t index = 0; index < chosen.size(); ++index)
    {
        const LinkedViewRequest& request = chosen[index];
        const std::size_t parent = recordOf[request.SeenBy];
        if (parent == kNoRecord)
            continue;
        const PixelRect scissor = ScissorForBounds(request.Screen, state.TargetExtent());
        if (active >= views.size() || scissor.IsEmpty() || state.AddView(request, active, parent, scissor) == nullptr)
        {
            views[parent].FlatApertures.push_back(request.Near);
            continue;
        }
        recordOf[index + 1] = active;
        RenderViewFrame& view = views[active];
        StoragePartitionSet& partitions = Partitions[active - 1];
        view.Camera = request.Camera;
        view.Camera.ViewFrustum = NarrowFrustumToBounds(view.Camera.ViewFrustum, view.Camera.ViewProjection,
                                                        ScissorScreenBounds(scissor, state.TargetExtent()));
        view.Camera.ExcludedEntity = main.Camera.ExcludedEntity;
        view.Camera.ExcludedImage =
            ImageSeenThrough(views[parent].Camera.ExcludedImage, request.Key.Link, request.Key.Near);
        view.DirectionProjection = main.DirectionProjection;
        view.FlatApertures.clear();
        PartitionsSeenThrough(request, partitions);

        const std::size_t posed = poses != nullptr ? poses->Instances.size() : 0;
        if (poses != nullptr)
            poses->IndexInstances();
        ExtractQueue(inputs.Entities, partitions, inputs.Caches, inputs.InterpolationAlpha, view, poses, nullptr,
                     inputs.Straddling);
        if (poses != nullptr)
            for (std::size_t instance = posed; instance < poses->Instances.size(); ++instance)
                poses->Instances[instance].LinkedOnly = true;

        // The main view's tunables, taken whole; extraction writes the lights.
        view.Lights = main.Lights;
        view.Lights.Reset();
        ExtractLights(inputs.Entities, partitions, view, inputs.Probes);
        if (inputs.Particles != nullptr && inputs.ParticleMeshes != nullptr)
        {
            const ParticleBudgets left = ParticleBudgetsLeft(inputs.ParticleBudget, views.first(active));
            ParticleMeshSource meshes = *inputs.ParticleMeshes;
            meshes.Budget = left.MeshInstances;
            ExtractParticles(*inputs.Particles, view, left.Instances, inputs.Caches.Textures, meshes, inputs.Jobs);
        }
        ++active;
    }

    for (const LinkedViewFlatAperture& flat : Selection.Flat())
        if (recordOf[flat.SeenBy] != kNoRecord)
            views[recordOf[flat.SeenBy]].FlatApertures.push_back(flat.Frame);
    for (const LinkedViewRequest& dropped : Selection.OverCap())
        if (recordOf[dropped.SeenBy] != kNoRecord)
            views[recordOf[dropped.SeenBy]].FlatApertures.push_back(dropped.Near);
    return active;
}
