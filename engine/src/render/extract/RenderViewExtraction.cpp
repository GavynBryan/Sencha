#include <render/extract/RenderViewExtraction.h>

#include <render/LinkedViewCamera.h>
#include <render/ProbeVolumeSet.h>

#include <algorithm>

RenderViewExtraction::RenderViewExtraction(Logger* log)
    : Meshes(log)
{
}

void RenderViewExtraction::ExtractQueue(const World& world, const StoragePartitionSet& partitions,
                                        const RenderExtractCaches& caches, double interpolationAlpha,
                                        RenderViewFrame& view, SkinnedPoseFrameData* poses, OutlineFrame* outlines)
{
    Meshes.Extract(world, partitions, caches, view.Camera, view.Queue, interpolationAlpha, poses, outlines);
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
    main.ShowsLinkedViews = true;
    state.SetTargetExtent(LinkedViewTargetExtent(inputs.Extent, inputs.Scale));
    const ApertureOcclusionInputs occlusion =
        inputs.Physics != nullptr && inputs.Visible != nullptr
            ? ApertureOcclusionInputs{ .Physics = inputs.Physics,
                                       .Entities = &inputs.Entities,
                                       .Visible = inputs.Visible,
                                       .Seen = &main.Queue,
                                       .Extent = inputs.Extent }
            : ApertureOcclusionInputs{};
    Selection.Select(inputs.Active, inputs.Waiting, main.Camera, inputs.Settings, state.HeldLastFrame(), occlusion);
    // A hidden request drawn flat is seen by nobody, so it is no drop.
    const auto seenOverCap =
        std::ranges::count_if(Selection.OverCap(), [](const LinkedViewRequest& request) { return !request.Hidden; });
    state.NoteRequests(static_cast<std::uint32_t>(Selection.Requests().size()), static_cast<std::uint32_t>(seenOverCap));
    for (const ApertureFrame& flat : Selection.Flat())
        main.FlatApertures.push_back(flat);
    for (const LinkedViewRequest& dropped : Selection.OverCap())
        main.FlatApertures.push_back(dropped.Near);

    std::size_t active = 1;
    for (const LinkedViewRequest& request : Selection.Chosen())
    {
        const PixelRect scissor = ScissorForBounds(request.Screen, state.TargetExtent());
        if (active >= views.size() || scissor.IsEmpty() || state.AddView(request, active, scissor) == nullptr)
        {
            main.FlatApertures.push_back(request.Near);
            continue;
        }
        RenderViewFrame& view = views[active];
        StoragePartitionSet& partitions = Partitions[active - 1];
        view.Camera = CarryCameraThroughLink(main.Camera, request.Mapping, request.Far);
        view.DirectionProjection = main.DirectionProjection;
        PartitionsSeenThrough(request, partitions);

        const std::size_t posed = poses != nullptr ? poses->Instances.size() : 0;
        if (poses != nullptr)
            poses->IndexInstances();
        ExtractQueue(inputs.Entities, partitions, inputs.Caches, inputs.InterpolationAlpha, view, poses, nullptr);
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
        CollectAperturesSeenInView(inputs.Active, inputs.Waiting, view.Camera, request.FarZone, view.FlatApertures);
        ++active;
    }
    return active;
}
