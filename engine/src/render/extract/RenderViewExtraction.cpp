#include <render/extract/RenderViewExtraction.h>

#include <render/LinkedViewCamera.h>
#include <render/ProbeVolumeSet.h>

#include <algorithm>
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
    // Every view chosen gets the next record, so a view's record is its eye's number in the selection.
    static_assert(kMainEye == kMainRenderView);
    LinkedViewSettings settings = inputs.Settings;
    settings.MaxViews = state.TargetExtent().IsEmpty()
        ? 0u
        : static_cast<std::uint32_t>(std::min<std::size_t>({ settings.MaxViews, kMaxLinkedViews, views.size() - 1 }));
    Selection.Select(inputs.Active, inputs.Waiting, main.Camera, settings, state.HeldLastFrame());

    for (const LinkedViewRequest& request : Selection.Chosen())
    {
        const PixelRect scissor = ScissorForBounds(request.Screen, state.TargetExtent());
        const bool roomLeft = !scissor.IsEmpty() && 1 + state.Views().size() < views.size();
        LinkedView* added = roomLeft ? state.AddView(request, request.SeenBy, scissor) : nullptr;
        if (added == nullptr)
            break;
        const std::size_t active = added->Record;
        const std::size_t parent = request.SeenBy;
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
    }

    // A request seen by an eye with no record is not drawn even flat; one chosen without a
    // record of its own is counted with those past the cap.
    const std::size_t records = 1 + state.Views().size();
    const std::size_t unplaced = Selection.Chosen().size() - state.Views().size();
    state.NoteRequests(LinkedViewRequestCounts{
        .Requested = static_cast<std::uint32_t>(Selection.Requests().size()),
        .OverCap = static_cast<std::uint32_t>(Selection.OverCap().size() + unplaced),
        .DepthLimited = Selection.DepthLimitedCount(),
        .BelowArea = Selection.BelowAreaCount(),
    });
    for (const LinkedViewRequest& request : Selection.Chosen().subspan(state.Views().size()))
        if (request.SeenBy < records)
            views[request.SeenBy].FlatApertures.push_back(request.Near);
    for (const LinkedViewFlatAperture& flat : Selection.Flat())
        if (flat.SeenBy < records)
            views[flat.SeenBy].FlatApertures.push_back(flat.Frame);
    for (const LinkedViewRequest& dropped : Selection.OverCap())
        if (dropped.SeenBy < records)
            views[dropped.SeenBy].FlatApertures.push_back(dropped.Near);
    return records;
}
