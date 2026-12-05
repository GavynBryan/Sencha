#include <app/DefaultRenderPipeline.h>

#include <app/EngineConsoleBuiltins.h>
#include <camera/PresentedFrame.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <particles/ParticleRuntime.h>
#include <render/LinkedViewCamera.h>
#include <zone/ResolvedLinks.h>
#include <render/RenderLightCVars.h>
#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderStats.h>
#include <world/transform/TransformComponents.h>

#ifdef SENCHA_ENABLE_VULKAN
#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <render/feature/DebugLineRenderFeature.h>
#include <render/feature/LinkedViewCompositeFeature.h>
#include <render/feature/LinkedViewRenderFeature.h>
#include <render/feature/MeshRenderFeature.h>
#include <render/feature/OutlineRenderFeature.h>
#include <render/feature/OutputRenderFeature.h>
#include <render/feature/ParticleMeshRenderFeature.h>
#include <render/feature/ParticleRenderFeature.h>
#include <render/feature/PostRenderFeature.h>
#include <render/feature/ShadowRenderFeature.h>
#include <render/feature/SkinnedPoseRenderFeature.h>
#include <render/feature/SkyRenderFeature.h>
#endif

#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <variant>

namespace
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    RenderDebugView ReadDebugViewCVar(const ConsoleRegistry* console)
    {
        RenderDebugView view = RenderDebugView::None;
        (void)ParseRenderDebugView(
            ReadCVarString(console, "render.debug.view", ""), view);
        return view;
    }
#endif

    [[nodiscard]] std::uint32_t ReadParticleBudget(const ConsoleRegistry* console)
    {
        return static_cast<std::uint32_t>(std::max(
            ReadCVarDouble(console, "render.particles.max_instances", static_cast<double>(kDefaultParticleInstanceBudget)),
            0.0));
    }

    [[nodiscard]] std::uint32_t ReadMeshParticleBudget(const ConsoleRegistry* console)
    {
        return static_cast<std::uint32_t>(std::max(ReadCVarDouble(console, "render.particles.max_mesh_instances",
                                                                  static_cast<double>(kDefaultParticleMeshInstanceBudget)),
                                                   0.0));
    }

    [[nodiscard]] LinkedViewSettings ReadLinkedViewSettings(const ConsoleRegistry* console)
    {
        const LinkedViewSettings defaults;
        const double views = ReadCVarDouble(console, "render.linked_views.max", static_cast<double>(defaults.MaxViews));
        const double area = ReadCVarDouble(console, "render.linked_views.min_area", static_cast<double>(defaults.MinArea));
        return LinkedViewSettings{
            .MaxViews = static_cast<std::uint32_t>(std::clamp(std::round(views), 0.0, static_cast<double>(kMaxLinkedViews))),
            .MinArea = static_cast<float>(std::clamp(area, 0.0, 1.0)),
        };
    }

    [[nodiscard]] LinkedViewSurfaceLook ReadLinkedViewLook(const ConsoleRegistry* console)
    {
        const LinkedViewSurfaceLook defaults;
        const auto read = [&](const char* name, float fallback) {
            return static_cast<float>(ReadCVarDouble(console, name, static_cast<double>(fallback)));
        };
        return LinkedViewSurfaceLook{
            .Depth = std::max(read("render.linked_views.surface_depth", defaults.Depth), 0.0f),
            .FallbackColor = Vec3d(read("render.linked_views.fallback_r", defaults.FallbackColor.X),
                                   read("render.linked_views.fallback_g", defaults.FallbackColor.Y),
                                   read("render.linked_views.fallback_b", defaults.FallbackColor.Z)),
        };
    }

    void ApplyRendererTunables(const ConsoleRegistry* console, RenderLightSet& lights)
    {
        ApplyRendererCVars(console, lights);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        // Not part of the shared reader: the editor drives this from its own
        // view menu, so the cvar is only the game's source for it.
        lights.DebugView = ReadDebugViewCVar(console);
#endif
    }
}

DefaultRenderPipeline::DefaultRenderPipeline(LoggingProvider* logging,
                                             const ConsoleRegistry* console)
    : Log(logging ? &logging->GetLogger<DefaultRenderPipeline>() : nullptr)
    , Logging(logging)
    , Console(console)
    , RenderExtractor(logging ? &logging->GetLogger<RenderExtractionSystem>() : nullptr)
{
}

void DefaultRenderPipeline::SetAssetStores(StaticMeshCache& meshes,
                                           MaterialCache& materials,
                                           MaterialSetCache& materialSets,
                                           TextureCache* textures,
                                           const SkinnedMeshCache* skinnedMeshes,
                                           const SkeletonCache* skeletons)
{
    Meshes = &meshes;
    SkinnedMeshes = skinnedMeshes;
    Skeletons = skeletons;
    Materials = &materials;
    MaterialSets = &materialSets;
    Textures = textures;
}

bool DefaultRenderPipeline::AddMeshRenderFeature(GraphicsServices& graphics)
{
#ifdef SENCHA_ENABLE_VULKAN
    if (Meshes == nullptr || Materials == nullptr)
        return false;

    Swapchain = &graphics.Frames.PrimarySwapchain();

    // Declared edges, not call order. Each one is a real constraint that used
    // to live in a comment above the call that happened to satisfy it:
    //
    //   shadow -> pose   posed skinned geometry exists before anything that
    //                    will draw it as a caster.
    //   mesh   -> shadow the shadow feature's Setup creates the lighting set
    //                    layout the forward pass builds its pipeline layout
    //                    against, and Offscreen records the atlas before
    //                    MainColor samples it.
    //   mesh   -> sky    within MainColor the background fills the view with
    //                    no depth test, so it records first.
    //   mesh   -> particle meshes  opaque mesh particles write depth before the
    //                    meshes' blended surfaces test against it; they need
    //                    the background drawn, so they follow the sky.
    //   lines  -> mesh   depth-tested debug lines need the scene's depth.
    //   lines  -> output a diagnostic keeps its exact colour, so it draws over
    //                    the scene after the transform rather than through it.
    //
    // Staging order below is deliberately not the resolved order: the resolver
    // produces the order, and the goldens are what prove it.
    static constexpr std::string_view kPose = "runtime_skinned_pose";
    static constexpr std::string_view kShadow = "runtime_shadow";
    static constexpr std::string_view kSky = "runtime_sky";
    static constexpr std::array<std::string_view, 1> kShadowDeps{ kPose };
    static constexpr std::string_view kMesh = "runtime_mesh";
    static constexpr std::string_view kParticleMeshes = "runtime_particle_meshes";
    static constexpr std::array<std::string_view, 1> kParticleMeshDeps{ kSky };
    static constexpr std::string_view kLinkedViewSurfaces = "runtime_linked_view_surfaces";
    static constexpr std::array<std::string_view, 2> kLinkedViewSurfaceDeps{ kSky, kParticleMeshes };
    static constexpr std::array<std::string_view, 4> kMeshDeps{ kShadow, kSky, kParticleMeshes, kLinkedViewSurfaces };
    static constexpr std::array<std::string_view, 2> kLinkedViewDeps{ kShadow, "runtime_mesh" };
    static constexpr std::string_view kOutput = "runtime_output";
    static constexpr std::array<std::string_view, 2> kDebugLineDeps{ kMesh, kOutput };

    auto bindings = std::make_shared<LightBindings>();
    // Constructed before the mesh feature is staged, which captures it: staging
    // order is free, but the values a feature is constructed with are not.
    if (SkinnedMeshes != nullptr)
        SkinnedPoses = std::make_shared<SkinnedPoseFrameData>();

    RenderViewFrame& main = MainView();
    MeshRenderFeature* mesh = graphics.MainRenderer.StageFeature(
        std::make_unique<MeshRenderFeature>(
            main.Queue, *Meshes, *Materials, main.Camera, main.Lights, bindings,
            SkinnedMeshes, SkinnedPoses, &ProbeVolumes),
        FeatureRegistration{ .Id = kMesh, .DependsOn = kMeshDeps });

    // Takes the mesh feature's pass by reference, and writes its mask before the
    // post feature so the frame it leaves behind is the one the chain sees.
    static constexpr std::string_view kOutline = "runtime_outline";
    static constexpr std::array<std::string_view, 1> kOutlineDeps{ kMesh };
    static constexpr std::array<std::string_view, 1> kPostDeps{ kOutline };
    graphics.MainRenderer.StageFeature(
        std::make_unique<OutlineRenderFeature>(mesh->ForwardPass(), Outlines, main.Camera, *Meshes, *Materials,
                                               SkinnedMeshes),
        FeatureRegistration{ .Id = kOutline, .DependsOn = kOutlineDeps });

    graphics.MainRenderer.StageFeature(
        std::make_unique<ParticleMeshRenderFeature>(main.Camera, main.Lights, main.Particles),
        FeatureRegistration{ .Id = kParticleMeshes, .DependsOn = kParticleMeshDeps });

    // After the meshes, so particles test against the scene's depth and blend
    // over every surface, the blended ones included.
    static constexpr std::array<std::string_view, 1> kParticleDeps{ kMesh };
    graphics.MainRenderer.StageFeature(
        std::make_unique<ParticleRenderFeature>(main.Camera, main.Particles),
        FeatureRegistration{ .Id = "runtime_particles", .DependsOn = kParticleDeps });

    graphics.MainRenderer.StageFeature(
        std::make_unique<DebugLineRenderFeature>(main.Camera, DebugLines),
        FeatureRegistration{ .Id = "runtime_debug_lines", .DependsOn = kDebugLineDeps });

    graphics.MainRenderer.StageFeature(
        std::make_unique<OutputRenderFeature>(Output),
        FeatureRegistration{ .Id = kOutput });

    if (PostEffects != nullptr)
    {
        graphics.MainRenderer.StageFeature(
            std::make_unique<PostRenderFeature>(*PostEffects, PostEffectsThisFrame, Output),
            FeatureRegistration{ .Id = "runtime_post", .DependsOn = kPostDeps });
    }

    graphics.MainRenderer.StageFeature(
        std::make_unique<SkyRenderFeature>(main.Camera, main.Lights),
        FeatureRegistration{ .Id = kSky });

    graphics.MainRenderer.StageFeature(
        std::make_unique<ShadowRenderFeature>(
            bindings, main.Lights, ShadowCasters, *Meshes, Residency, std::span<RenderViewFrame>(Views),
            &ActiveViewCount),
        FeatureRegistration{ .Id = kShadow,
                             .DependsOn = SkinnedMeshes != nullptr
                                 ? std::span<const std::string_view>(kShadowDeps)
                                 : std::span<const std::string_view>{} });

    if (SkinnedMeshes != nullptr)
    {
        graphics.MainRenderer.StageFeature(
            std::make_unique<SkinnedPoseRenderFeature>(
                SkinnedPoses, *SkinnedMeshes,
                SkinnedPoseBudget{ graphics.SkinnedPoseDispatchesPerFrame, graphics.SkinnedPaletteBytesPerFrame }),
            FeatureRegistration{ .Id = kPose });
    }

    // Staged last, so the features above keep the order they resolved to before
    // linked views existed; the dependencies alone place these two.
    graphics.MainRenderer.StageFeature(
        std::make_unique<LinkedViewCompositeFeature>(LinkedViews, main.Camera),
        FeatureRegistration{ .Id = kLinkedViewSurfaces, .DependsOn = kLinkedViewSurfaceDeps });
    graphics.MainRenderer.StageFeature(
        std::make_unique<LinkedViewRenderFeature>(LinkedViews, std::span<RenderViewFrame>(Views), *mesh, *Meshes,
                                                  *Materials, SkinnedMeshes),
        FeatureRegistration{ .Id = "runtime_linked_views", .DependsOn = kLinkedViewDeps });

    if (!graphics.MainRenderer.CommitStagedFeatures())
        return false;

    // Probe residency shares the lighting set: it swaps binding-2 slots as
    // zones stream and hands headers to extraction. Uploads only ever happen
    // after the shadow feature's Setup has created the set.
    ProbeVolumes.Setup(GpuImages{&graphics.Images}, bindings, Logging);
    return true;
#else
    (void)graphics;
    return false;
#endif
}

void DefaultRenderPipeline::PublishExtractionStats(RenderStats& stats) const
{
    const RenderViewFrame& main = MainView();
    stats.LightsVisible = main.LightCounts.Packed;
    stats.LightsDroppedAtCap = main.LightCounts.DroppedAtCap();
    stats.ShadowCastingLights = static_cast<std::uint32_t>(
        main.SpotShadowRequests.size() + main.PointShadowRequests.size());
    stats.CasterDiffEvents = static_cast<std::uint32_t>(CasterEvents.size());

    stats.ProbeVolumesResident =
        static_cast<std::uint32_t>(ProbeVolumes.ResidentVolumeCount());

    const ShadowFrameStats& shadow = Residency.FrameStats();
    stats.ShadowSlotsHeld = shadow.Spot.HeldRequests + shadow.Point.HeldRequests;
    stats.ShadowCacheHits = shadow.Spot.CachedSlots + shadow.Point.CachedSlots;
    stats.ShadowRequestsDenied =
        shadow.Spot.DeniedRequests + shadow.Point.DeniedRequests;
    stats.PointShadowCubesHeld = shadow.Point.HeldRequests;

    for (std::uint32_t slot = 0; slot < kMaxSpotShadows; ++slot)
    {
        const SpotShadowSlotInfo info = Residency.SlotInfo(slot);
        if (!info.Live || !info.Allocation.IsValid())
            continue;
        // D16 tiles: two bytes per texel.
        stats.ShadowTileBytes += static_cast<std::uint64_t>(info.Allocation.Size)
                               * info.Allocation.Size * 2u;
        if (info.Allocation.Size >= 1024)
            ++stats.AtlasTiles1024;
        else if (info.Allocation.Size >= 512)
            ++stats.AtlasTiles512;
        else
            ++stats.AtlasTiles256;
    }
}

void DefaultRenderPipeline::ExtractParticles(const World& world, CpuScopeTimings* scopes)
{
    const ParticleRuntime* runtime = world.TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return;
    const ParticleUpdateStats& update = runtime->LastUpdate();
    if (scopes != nullptr && update.UpdateMilliseconds >= 0.0)
    {
        scopes->Add(CpuScope::ParticleSimulate, update.UpdateMilliseconds);
        scopes->Add(CpuScope::ParticleCollide, update.CollideMilliseconds);
    }
    {
        CpuScopeTimer timer(scopes, CpuScope::ParticleExtract);
        ExtractViewParticles(*runtime, MainView(), ReadParticleBudget(Console), ReadMeshParticleBudget(Console));
    }
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    RenderStats& stats = *Instrumentation->Stats;
    stats.ParticlesLive = runtime->LiveParticles();
    stats.ParticleCapacity = runtime->Blocks().Capacity();
    stats.ParticleMemoryBytes = runtime->Blocks().MemoryBytes();
    stats.ParticleEffectsActive = static_cast<std::uint32_t>(runtime->ActiveEffects());
    stats.ParticleEmittersActive = static_cast<std::uint32_t>(runtime->ActiveEmitters());
    stats.ParticlesSpawned = update.Spawned;
    stats.ParticlesExpired = update.Expired;
    stats.ParticlesRefused = update.RefusedParticles;
    stats.ParticleEffectsRefused = update.RefusedEffects + update.RefusedRequests + update.RefusedLocalCollision;
    stats.ParticleRaysCast = update.RaysCast;
    stats.ParticleRaysRefused = update.RaysRefused;
    stats.ParticlesDestroyedOutOfRays = update.DestroyedOutOfRays;
    stats.ParticleCollisions = update.Collisions;
    stats.ParticleContactEffects = update.ContactEffects;
    stats.ParticleContactEffectsRefused = update.RefusedContactEffects;
    stats.ParticleEffectsPaused = update.EffectsPaused;
    stats.ParticleEffectsFar = update.EffectsFar;
    const ParticleRenderFrame& particles = MainView().Particles;
    stats.ParticleEmittersCulled = particles.EmittersCulled;
    stats.ParticlesVisible = particles.ParticlesVisible;
    stats.ParticleMeshesVisible = particles.MeshParticlesVisible;
}

void DefaultRenderPipeline::ExtractViewParticles(const ParticleRuntime& runtime, RenderViewFrame& view,
                                                 std::uint32_t budget, std::uint32_t meshBudget)
{
    ParticleExtraction.Extract(runtime, view.Camera, Textures, budget, view.Particles,
                               Meshes != nullptr ? ParticleMeshSourceOf(*Meshes, meshBudget)
                                                 : ParticleMeshSource{ .Find = {}, .Get = {}, .Budget = meshBudget },
                               Jobs);
}

void DefaultRenderPipeline::ExtractViewLights(const World& world, const StoragePartitionSet& partitions,
                                              RenderViewFrame& view)
{
    // Back on by default before the tunables read, which takes the current
    // value as its default: leaving the empty frame's cleared flag in place
    // would latch the sky off for the rest of the session whenever the cvar
    // is unset.
    view.Lights.SkyEnabled = true;
    ApplyRendererTunables(Console, view.Lights);
    LightExtractor.Extract(world, partitions, view.Camera, view.Lights, view.SpotShadowRequests,
                           view.PointShadowRequests, &view.LightCounts);
    ProbeVolumes.AppendActive(partitions, view.Lights);
}

void DefaultRenderPipeline::ExtractLinkedViews(const World& world, const StoragePartitionSet& visible,
                                               double interpolationAlpha, RenderExtent extent)
{
    LinkedViews.BeginFrame();
    ActiveViewCount = 1;
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    if (links == nullptr || (links->Active().empty() && links->Waiting().empty()))
        return;

    RenderViewFrame& main = MainView();
    const LinkedViewSettings settings = ReadLinkedViewSettings(Console);
    LinkedViews.Look = ReadLinkedViewLook(Console);
    LinkedViews.SetTargetExtent(LinkedViewTargetExtent(
        extent, static_cast<float>(ReadCVarDouble(Console, "render.linked_views.scale", 1.0))));
    LinkedViewChoice.Select(links->Active(), links->Waiting(), main.Camera, visible, settings,
                            LinkedViews.HeldLastFrame());
    LinkedViews.NoteRequests(static_cast<std::uint32_t>(LinkedViewChoice.Requests().size()),
                             static_cast<std::uint32_t>(LinkedViewChoice.OverCap().size()));
    for (const ApertureFrame& flat : LinkedViewChoice.Flat())
        LinkedViews.MainFlat().push_back(flat);
    for (const LinkedViewRequest& dropped : LinkedViewChoice.OverCap())
        LinkedViews.MainFlat().push_back(dropped.Near);

    const ParticleRuntime* particles = world.TryGetResource<ParticleRuntime>();
    const std::uint32_t particleBudget = ReadParticleBudget(Console);
    const std::uint32_t meshParticleBudget = ReadMeshParticleBudget(Console);
    const RenderExtractCaches caches{ *Meshes, *Materials, *MaterialSets, Textures, SkinnedMeshes, Skeletons };
    for (const LinkedViewRequest& request : LinkedViewChoice.Chosen())
    {
        const std::size_t record = ActiveViewCount;
        StoragePartitionSet& partitions = LinkedViewPartitions[record - 1];
        if (LinkedViews.AddView(request, record, ScissorForBounds(request.Screen, LinkedViews.TargetExtent()))
            == nullptr)
            break;
        RenderViewFrame& view = Views[record];
        view.Camera = CarryCameraThroughLink(main.Camera, request.Mapping, request.Far);
        PartitionsSeenThrough(request, partitions);

        if (SkinnedPoses != nullptr)
            SkinnedPoses->IndexInstances();
        RenderExtractor.Extract(world, partitions, caches, view.Camera, view.Queue, interpolationAlpha,
                                SkinnedPoses.get(), nullptr);
        view.Queue.SortOpaque();
        ExtractViewLights(world, partitions, view);
        if (particles != nullptr)
        {
            const std::span<const RenderViewFrame> earlier = std::span<const RenderViewFrame>(Views).first(record);
            ExtractViewParticles(*particles, view, ParticleBudgetLeft(particleBudget, earlier),
                                 MeshParticleBudgetLeft(meshParticleBudget, earlier));
        }
        CollectAperturesSeenInView(links->Active(), links->Waiting(), view.Camera, request.FarZone,
                                   LinkedViews.FlatIn(record - 1));
        ++ActiveViewCount;
    }

    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    for (const RenderViewFrame& view : ActiveViews().subspan(1))
        Instrumentation->Stats->ParticlesDroppedFromLinkedViews +=
            view.Particles.ParticlesOverBudget + view.Particles.MeshParticlesOverBudget;
}

void DefaultRenderPipeline::PublishEmptyFrameOutputs()
{
    for (RenderViewFrame& view : Views)
        view.Reset();
    ActiveViewCount = 1;
    LinkedViews.BeginFrame();
    if (SkinnedPoses != nullptr)
        SkinnedPoses->Reset();
    CasterEvents.clear();
    Residency.ClearFrameSchedule();
    DebugLines.Clear();
    PostEffectsThisFrame.Entries.clear();
    Outlines.Reset();
}

void DefaultRenderPipeline::ExtractRender(RenderExtractContext& ctx)
{
    PublishEmptyFrameOutputs();

    if (Meshes == nullptr || Materials == nullptr || MaterialSets == nullptr)
        return;

#ifdef SENCHA_ENABLE_VULKAN
    if (Swapchain == nullptr)
        return;
    const VkExtent2D swapchainExtent = Swapchain->GetExtent();
    const RenderExtent extent{ swapchainExtent.width, swapchainExtent.height };
#else
    (void)ctx;
    return;
#endif

    World& world = ctx.Entities;
    const ActiveCameraService* activeCamera =
        world.TryGetResource<ActiveCameraService>();
    if (activeCamera == nullptr || !activeCamera->HasActive())
        return;

    const PresentedFrame& presented = EnsurePresentedFrame(
        world, ctx.Runtime.GetSimulationClock(), ctx.Presentation, extent, ctx.Partitions);
    RenderViewFrame& main = MainView();
    if (!CameraRenderDataSystem::Build(presented, world, main.Camera))
        return;
    ExtractOutlines(world, Outlines, ctx.PixelsPerDp);

    CpuScopeTimings* scopes =
        Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr;

    {
        CpuScopeTimer timer(scopes, CpuScope::Extraction);
        RenderExtractor.Extract(
            world, ctx.Partitions,
            RenderExtractCaches{ *Meshes, *Materials, *MaterialSets, Textures,
                                 SkinnedMeshes, Skeletons },
            main.Camera, main.Queue, ctx.Presentation.Alpha, SkinnedPoses.get(),
            Outlines.IsEmpty() ? nullptr : &Outlines);
        main.Queue.SortOpaque();
        Outlines.Finish(main.Camera.ViewProjection);
    }

    ExtractParticles(world, scopes);

    {
        CpuScopeTimer timer(scopes, CpuScope::LightSelection);
        ExtractViewLights(world, ctx.Partitions, main);
        OutputTransformParams authored;
        ApplyOutputTransformCVars(Console, authored);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        Output = OutputTransformForView(authored, main.Lights.DebugView);
#else
        Output = authored;
#endif
    }

    {
        CpuScopeTimer timer(scopes, CpuScope::LinkedViewExtraction);
        ExtractLinkedViews(world, ctx.Partitions, ctx.Presentation.Alpha, extent);
    }

    {
        CpuScopeTimer timer(scopes, CpuScope::ShadowGather);
        const bool wantsCasterEvents = Residency.HasOnChangeSlots();
        ShadowCasterExtractor.Extract(
            world, ctx.Partitions, *Meshes, *Materials, *MaterialSets,
            ShadowCasters, wantsCasterEvents, ctx.Presentation.Alpha);

        if (wantsCasterEvents)
        {
            // The retained table is only as fresh as the last frame that built
            // records, so the first frame after a gap adopts the current set as
            // the baseline instead of reporting every caster as new. Events
            // resume the frame after.
            CasterDiff.Apply(ShadowCasters.Records, CasterRecordsWereBuilt, CasterEvents);
        }
        CasterRecordsWereBuilt = wantsCasterEvents;
    }

    {
        CpuScopeTimer timer(scopes, CpuScope::ShadowResidency);
        ShadowRequests.Merge(ActiveViews());
        Residency.Update(ShadowRequests.Spot(), ShadowRequests.Point(), CasterEvents,
                         EngineConsoleBuiltins::ReadShadowResidencyBudgets(Console));
        for (RenderViewFrame& view : ActiveViews())
            ShadowRequests.ApplyGrants(Residency, view);
    }

    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
        PublishExtractionStats(*Instrumentation->Stats);

    ExtractDebugLines(world, DebugLines);
    if (PostEffects != nullptr)
        ExtractPostEffects(world, presented.Camera, *PostEffects, ctx.Runtime.GetCurrentFrame().WallTime.Elapsed,
                           PostEffectsThisFrame);

    if (Log != nullptr)
    {
        // Filling the cap exactly drops nothing; only candidates beyond it do.
        const std::uint32_t dropped = main.LightCounts.DroppedAtCap();
        if (dropped > 0 && !LightCapWarned)
        {
            Log->Warn("Light cap ({}) reached; {} light(s) dropped this frame",
                      kMaxForwardLights, dropped);
            LightCapWarned = true;
        }
        else if (dropped == 0)
        {
            LightCapWarned = false;
        }
    }

}
