#include <render/extract/RenderViewExtraction.h>

#include <core/logging/Logger.h>
#include <render/LinkedViewCamera.h>
#include <render/ProbeVolumeSet.h>
#include <render/outline/OutlineFrame.h>

#include <algorithm>
#include <cassert>
#include <cstdint>

namespace
{
[[nodiscard]] bool LightImagesMayAppear(const LinkedViewExtractInputs& inputs)
{
    return inputs.Visible != nullptr && inputs.MaxLightImages != 0 && AnyLinkCarriesLiveLight(inputs.Active);
}
} // namespace

RenderViewExtraction::RenderViewExtraction(Logger* log)
    : Log(log)
    , Meshes(log)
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

void RenderViewExtraction::EndWithoutLinkedViews(RenderViewRecords& views, LinkedViewFrame& state)
{
    views.ClearLinked();
    state.BeginFrame();
    if (FailureEpisodesMayBeOpen)
        EndFailureReports();
}

void RenderViewExtraction::EndFailureReports()
{
    FinishLightImages();
    ReportClosedOpenings(0);
    FailureEpisodesMayBeOpen = false;
}

std::span<const LightImageCandidate> RenderViewExtraction::GatherLightImages(const LinkedViewExtractInputs& inputs,
                                                                             float shadowSoftness)
{
    if (!LightImagesMayAppear(inputs))
        return {};
    return LinkedLights.Gather(inputs.Entities, *inputs.Visible, inputs.Active,
                               inputs.MaxShadowedLightImages != 0 ? std::optional(shadowSoftness) : std::nullopt);
}

void RenderViewExtraction::FinishLightImages()
{
    const LightImageReport report = LightImages.FinishFrame();
    ImageCounts = report.Counts;
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Lights carried through links dropped: {} of {} this frame past render.light_images.max a view; "
                  "counting until none are",
                  report.Counts.Dropped(), report.Counts.Candidates);
    if (report.Ended.has_value())
        Log->Info("Lights carried through links are all drawn again after {} frames that dropped {} in all",
                  report.Ended->Periods, report.Ended->Failures);
}

std::uint32_t RenderViewExtraction::CutOpenings(RenderViewRecords& views, const LinkedViewFrame& state,
                                                OutlineFrame* outlines)
{
    CutOpeningsWithViews(views, state);
    const std::uint32_t closed = CutFlatOpenings(views);
    for (std::size_t record = 0; record < views.Count(); ++record)
        if (!views[record].Queue.OpeningCuts().empty())
            views[record].Queue.SortOpaque();
    if (outlines != nullptr)
        CutOutlines(views.Main(), state, *outlines);
    return closed;
}

void RenderViewExtraction::CutOpeningsWithViews(RenderViewRecords& views, const LinkedViewFrame& state)
{
    static_assert(kMaxLinkedViews <= kMaxOpeningCuts, "an opening with a view behind it is always cut");
    for (const LinkedView& linked : state.Views())
        (void)views[linked.Parent].Queue.CutAtOpening(linked.Near);
}

std::uint32_t RenderViewExtraction::CutFlatOpenings(RenderViewRecords& views)
{
    std::uint32_t closed = 0;
    for (std::size_t record = 0; record < views.Count(); ++record)
    {
        RenderViewFrame& view = views[record];
        std::size_t kept = 0;
        for (std::size_t index = 0; index < view.FlatApertures.size(); ++index)
        {
            if (view.Queue.CutAtOpening(view.FlatApertures[index]))
                view.FlatApertures[kept++] = view.FlatApertures[index];
            else
                ++closed;
        }
        view.FlatApertures.resize(kept);
    }
    return closed;
}

void RenderViewExtraction::CutOutlines(const RenderViewFrame& main, const LinkedViewFrame& state, OutlineFrame& outlines)
{
    MainOpenings.clear();
    for (const LinkedView& linked : state.Views())
        if (linked.Parent == kMainRenderView)
            MainOpenings.push_back(linked.Near);
    MainOpenings.insert(MainOpenings.end(), main.FlatApertures.begin(), main.FlatApertures.end());
    outlines.CutAtOpenings(MainOpenings);
}

void RenderViewExtraction::ReportClosedOpenings(std::uint32_t closed)
{
    ClosedCount = closed;
    const RepeatedFailureLog::Report report = ClosedOpenings.EndPeriod(closed);
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Openings left closed: {} this frame past the {} a view can cut out of its walls; counting until "
                  "none are",
                  closed, kMaxOpeningCuts);
    if (report.Ended.has_value())
        Log->Info("Openings are all cut again after {} frames that left {} closed in all", report.Ended->Periods,
                  report.Ended->Failures);
}

void RenderViewExtraction::ExtractLinkedViews(const LinkedViewExtractInputs& inputs, RenderViewRecords& views,
                                              LinkedViewFrame& state, SkinnedPoseFrameData* poses)
{
    if (inputs.Active.empty() && inputs.Waiting.empty())
        return EndWithoutLinkedViews(views, state);
    views.ClearLinked();
    state.BeginFrame();

    RenderViewFrame& main = views.Main();
    main.ClampsSurfaceDepth = true;
    main.LightImageShadowRequests.clear();
    state.SetTargetExtent(LinkedViewTargetExtent(inputs.Extent, inputs.Scale));
    // Every view chosen gets the next record, so a view's record is its eye's number in the selection.
    static_assert(kMainEye == kMainRenderView);
    LinkedViewSettings settings = inputs.Settings;
    settings.MaxViews = state.TargetExtent().IsEmpty()
        ? 0u
        : std::min(settings.MaxViews, kMaxLinkedViews);
    Selection.Select(inputs.Active, inputs.Waiting, main.Camera, settings, state.HeldLastFrame());

    FailureEpisodesMayBeOpen = true;
    main.Lights.LightImagesMayAppear = LightImagesMayAppear(inputs);
    const std::span<const LightImageCandidate> images =
        GatherLightImages(inputs, main.Lights.ShadowSoftness);
    if (!images.empty())
        LightImages.Select(images, *inputs.Visible, main.Camera, LinkedViewPath{}, inputs.MaxLightImages, main.Lights,
                           &main.LightImageShadowRequests);

    ParticleBudgets particlesLeft = ParticleBudgetsLeft(inputs.ParticleBudget, main);
    for (const LinkedViewRequest& request : Selection.Chosen())
    {
        const PixelRect scissor = ScissorForBounds(request.Screen, state.TargetExtent());
        LinkedView* added = scissor.IsEmpty() ? nullptr : state.AddView(request, request.SeenBy, scissor);
        if (added == nullptr)
            break;
        const std::size_t active = added->Record;
        const std::size_t parent = request.SeenBy;
        RenderViewFrame& view = views.AddLinked();
        assert(&view == &views[active]);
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
        if (!images.empty())
            LightImages.Select(images, partitions, view.Camera, request.Path, inputs.MaxLightImages, view.Lights,
                               &view.LightImageShadowRequests);
        if (inputs.Particles != nullptr && inputs.ParticleMeshes != nullptr)
        {
            ParticleMeshSource meshes = *inputs.ParticleMeshes;
            meshes.Budget = particlesLeft.MeshInstances;
            ExtractParticles(*inputs.Particles, view, particlesLeft.Instances, inputs.Caches.Textures, meshes, inputs.Jobs);
            particlesLeft = ParticleBudgetsLeft(particlesLeft, view);
        }
    }

    FinishLightImages();

    // A request seen by an eye with no record is not drawn even flat; one chosen without a
    // record of its own is counted with those past the cap.
    const std::size_t unplaced = Selection.Chosen().size() - state.Views().size();
    state.NoteRequests(LinkedViewRequestCounts{
        .Requested = static_cast<std::uint32_t>(Selection.Requests().size()),
        .OverCap = static_cast<std::uint32_t>(Selection.OverCap().size() + unplaced),
        .DepthLimited = Selection.DepthLimitedCount(),
        .BelowArea = Selection.BelowAreaCount(),
    });
    const auto drawFlat = [&views](std::size_t seenBy, const ApertureFrame& aperture) {
        if (seenBy < views.Count())
            views[seenBy].FlatApertures.push_back(aperture);
    };
    for (const LinkedViewRequest& request : Selection.Chosen().subspan(state.Views().size()))
        drawFlat(request.SeenBy, request.Near);
    for (const LinkedViewFlatAperture& flat : Selection.Flat())
        drawFlat(flat.SeenBy, flat.Frame);
    for (const LinkedViewRequest& dropped : Selection.OverCap())
        drawFlat(dropped.SeenBy, dropped.Near);
    ReportClosedOpenings(CutOpenings(views, state, inputs.Outlines));
}
