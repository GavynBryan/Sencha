#include <app/DefaultRenderPipeline.h>

#include <app/EngineConsoleBuiltins.h>
#include <camera/PresentedFrame.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <particles/ParticleRuntime.h>
#include <render/LinkedViewCamera.h>
#include <render/MeshSweeps.h>
#include <render/MeshTints.h>
#include <zone/ResolvedLinks.h>
#include <render/RenderLightCVars.h>
#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderStats.h>
#include <world/transform/TransformComponents.h>

#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <render/decal_marks/DecalMarks.h>
#include <render/feature/DebugLineRenderFeature.h>
#include <render/feature/LinkedViewCompositeFeature.h>
#include <render/feature/LinkedViewRenderFeature.h>
#include <render/feature/BlendedMeshRenderFeature.h>
#include <render/feature/FluidRippleRenderFeature.h>
#include <render/feature/MeshRenderFeature.h>
#include <render/feature/MirroredMeshRenderFeature.h>
#include <render/feature/PolishedMeshRenderFeature.h>
#include <render/feature/OutlineRenderFeature.h>
#include <render/feature/OutputRenderFeature.h>
#include <render/feature/ParticleMeshRenderFeature.h>
#include <render/feature/ParticleRenderFeature.h>
#include <render/feature/PostRenderFeature.h>
#include <render/feature/ReflectionCaptureFeature.h>
#include <render/feature/ShadowRenderFeature.h>
#include <render/feature/SkinnedPoseRenderFeature.h>
#include <render/feature/SkyRenderFeature.h>

#include <algorithm>
#include <array>
#include <cmath>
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

    [[nodiscard]] ParticleBudgets ReadParticleBudgets(const ConsoleRegistry* console)
    {
        const auto read = [&](const char* name, std::uint32_t fallback) {
            return static_cast<std::uint32_t>(std::max(ReadCVarDouble(console, name, static_cast<double>(fallback)), 0.0));
        };
        return ParticleBudgets{ read("render.particles.max_instances", kDefaultParticleInstanceBudget),
                                read("render.particles.max_mesh_instances", kDefaultParticleMeshInstanceBudget) };
    }

    [[nodiscard]] std::uint32_t ReadLightImageCount(const ConsoleRegistry* console, const char* name,
                                                    std::uint32_t fallback)
    {
        constexpr double kMost = kMaxLightImages;
        const double value = ReadCVarDouble(console, name, static_cast<double>(fallback));
        return std::isnan(value) ? fallback
                                 : static_cast<std::uint32_t>(std::round(std::clamp(value, 0.0, kMost)));
    }

    [[nodiscard]] std::uint32_t ReadMaxLightImages(const ConsoleRegistry* console)
    {
        return ReadLightImageCount(console, "render.light_images.max", kMaxLightImages);
    }

    [[nodiscard]] std::uint32_t ReadMaxShadowedLightImages(const ConsoleRegistry* console)
    {
        return ReadLightImageCount(console, "render.light_images.max_shadowed", kDefaultShadowedLightImages);
    }

    [[nodiscard]] std::uint32_t ReadReflectionFacesPerFrame(const ConsoleRegistry* console)
    {
        const double value = ReadCVarDouble(console, "render.reflections.faces_per_frame", 1.0);
        return std::isnan(value) ? 1u : static_cast<std::uint32_t>(std::clamp(value, 0.0, double{ kReflectionCubeFaces }));
    }

    [[nodiscard]] LinkedViewSurfaceLook ReadLinkedViewLook(const ConsoleRegistry* console)
    {
        const LinkedViewSurfaceLook defaults;
        const auto read = [&](const char* name, float fallback) {
            return static_cast<float>(ReadCVarDouble(console, name, static_cast<double>(fallback)));
        };
        return LinkedViewSurfaceLook{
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
    , Extraction(logging ? &logging->GetLogger<RenderExtractionSystem>() : nullptr)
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
    if (Meshes == nullptr || Materials == nullptr)
        return false;

    Frames = &graphics.Frames;
    MarkBuffers = DecalMarkBuffers(GpuBuffers(&graphics.Buffers));

    // Declared edges, not call order. Each one is a real constraint that used
    // to live in a comment above the call that happened to satisfy it:
    //
    //   shadow -> pose   posed skinned geometry exists before anything that
    //                    will draw it as a caster.
    //   mesh   -> shadow the shadow feature's Setup creates the lighting set
    //                    layout the forward pass builds its pipeline layout
    //                    against, and Offscreen records the atlas before
    //                    MainColor samples it.
    //   mesh   -> ripples  a fluid's surface samples the rings' map.
    //   mesh   -> sky    within MainColor the background fills the view with
    //                    no depth test, so it records first.
    //   mesh   -> particle meshes  opaque mesh particles need the background
    //                    drawn, so they follow the sky.
    //   lines  -> mesh   depth-tested debug lines need the scene's depth.
    //   lines  -> output a diagnostic keeps its exact colour, so it draws over
    //                    the scene after the transform rather than through it.
    //
    // Staging order below is deliberately not the resolved order: the resolver
    // produces the order, and the goldens are what prove it.
    static constexpr std::string_view kPose = "runtime_skinned_pose";
    static constexpr std::string_view kShadow = "runtime_shadow";
    static constexpr std::string_view kSky = "runtime_sky";
    static constexpr std::string_view kFluidRipples = "runtime_fluid_ripples";
    static constexpr std::array<std::string_view, 1> kShadowDeps{ kPose };
    static constexpr std::string_view kMesh = "runtime_mesh";
    static constexpr std::string_view kParticleMeshes = "runtime_particle_meshes";
    static constexpr std::array<std::string_view, 1> kParticleMeshDeps{ kSky };
    static constexpr std::string_view kLinkedViewSurfaces = "runtime_linked_view_surfaces";
    static constexpr std::array<std::string_view, 2> kLinkedViewSurfaceDeps{ kSky, kParticleMeshes };
    static constexpr std::array<std::string_view, 5> kMeshDeps{ kShadow, kSky, kParticleMeshes, kLinkedViewSurfaces,
                                                                 kFluidRipples };
    static constexpr std::array<std::string_view, 3> kLinkedViewDeps{ kShadow, kFluidRipples, "runtime_mesh" };
    static constexpr std::string_view kLinkedViewScenes = "runtime_linked_views";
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
            main, *Meshes, *Materials, bindings, SkinnedMeshes, SkinnedPoses, &ProbeVolumes, &Ripples, &MarkBuffers),
        FeatureRegistration{ .Id = kMesh, .DependsOn = kMeshDeps });

    static constexpr std::string_view kBlendedMeshes = "runtime_blended_meshes";
    static constexpr std::string_view kPolishedMeshes = "runtime_polished_meshes";
    static constexpr std::array<std::string_view, 1> kDrawnThroughMeshDeps{ kMesh };
    // What is seen through glass or water has its reflections first.
    static constexpr std::array<std::string_view, 2> kBlendedMeshDeps{ kMesh, kPolishedMeshes };
    graphics.MainRenderer.StageFeature(
        std::make_unique<PolishedMeshRenderFeature>(main, *mesh),
        FeatureRegistration{ .Id = kPolishedMeshes, .DependsOn = kDrawnThroughMeshDeps });
    BlendedMeshRenderFeature* blendedMeshes = graphics.MainRenderer.StageFeature(
        std::make_unique<BlendedMeshRenderFeature>(main, *mesh),
        FeatureRegistration{ .Id = kBlendedMeshes, .DependsOn = kBlendedMeshDeps });
    graphics.MainRenderer.StageFeature(
        std::make_unique<MirroredMeshRenderFeature>(main, *mesh),
        FeatureRegistration{ .Id = "runtime_mirrored_meshes", .DependsOn = kDrawnThroughMeshDeps });

    // Takes the mesh feature's pass by reference, and writes its mask before the
    // post feature so the frame it leaves behind is the one the chain sees.
    static constexpr std::string_view kOutline = "runtime_outline";
    static constexpr std::array<std::string_view, 1> kOutlineDeps{ kMesh };
    static constexpr std::array<std::string_view, 1> kPostDeps{ kOutline };
    graphics.MainRenderer.StageFeature(
        std::make_unique<OutlineRenderFeature>(mesh->ForwardPass(), Outlines, main.Camera, *Meshes, *Materials,
                                               SkinnedMeshes),
        FeatureRegistration{ .Id = kOutline, .DependsOn = kOutlineDeps });

    ParticleMeshRenderFeature* particleMeshes = graphics.MainRenderer.StageFeature(
        std::make_unique<ParticleMeshRenderFeature>(main),
        FeatureRegistration{ .Id = kParticleMeshes, .DependsOn = kParticleMeshDeps });

    // Particles blend over every surface, the blended meshes included.
    static constexpr std::array<std::string_view, 1> kParticleDeps{ kBlendedMeshes };
    ParticleRenderFeature* particles = graphics.MainRenderer.StageFeature(
        std::make_unique<ParticleRenderFeature>(main),
        FeatureRegistration{ .Id = "runtime_particles", .DependsOn = kParticleDeps });

    graphics.MainRenderer.StageFeature(
        std::make_unique<DebugLineRenderFeature>(main.Camera, DebugLines),
        FeatureRegistration{ .Id = "runtime_debug_lines", .DependsOn = kDebugLineDeps });

    graphics.MainRenderer.StageFeature(
        std::make_unique<OutputRenderFeature>(Output),
        FeatureRegistration{ .Id = kOutput });

    if (PostEffects != nullptr)
    {
        static constexpr std::string_view kPost = "runtime_post";
        static constexpr std::array<std::string_view, 1> kScreenEffectDeps{ kPost };
        PostRenderFeature* post = graphics.MainRenderer.StageFeature(
            std::make_unique<PostRenderFeature>(*PostEffects, PostEffectsThisFrame, Output),
            FeatureRegistration{ .Id = kPost, .DependsOn = kPostDeps });
        graphics.MainRenderer.StageFeature(
            std::make_unique<ScreenEffectRenderFeature>(*post),
            FeatureRegistration{ .Id = "runtime_screen_effects", .DependsOn = kScreenEffectDeps });
    }

    graphics.MainRenderer.StageFeature(std::make_unique<FluidRippleRenderFeature>(Ripples),
                                       FeatureRegistration{ .Id = kFluidRipples });

    SkyRenderFeature* sky = graphics.MainRenderer.StageFeature(
        std::make_unique<SkyRenderFeature>(main),
        FeatureRegistration{ .Id = kSky });

    graphics.MainRenderer.StageFeature(
        std::make_unique<ShadowRenderFeature>(
            bindings, main.Lights, ShadowCasters, *Meshes, Residency, &Views),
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
    LinkedViewCompositeFeature* surfaces = graphics.MainRenderer.StageFeature(
        std::make_unique<LinkedViewCompositeFeature>(LinkedViews, main),
        FeatureRegistration{ .Id = kLinkedViewSurfaces, .DependsOn = kLinkedViewSurfaceDeps });
    LinkedViewRenderFeature* linkedViews = graphics.MainRenderer.StageFeature(
        std::make_unique<LinkedViewRenderFeature>(LinkedViews, Views),
        FeatureRegistration{ .Id = kLinkedViewScenes, .DependsOn = kLinkedViewDeps });

    // Optional work, so after every view that takes frame scratch before the scene.
    static constexpr std::array<std::string_view, 2> kReflectionDeps{ kShadow, kLinkedViewScenes };
    ReflectionCaptureFeature* reflections = graphics.MainRenderer.StageFeature(
        std::make_unique<ReflectionCaptureFeature>(Reflections, main, bindings),
        FeatureRegistration{ .Id = "runtime_reflections", .DependsOn = kReflectionDeps });
    reflections->SetContent({ sky, mesh });

    // The pointers are only compared until the commit succeeds.
    const std::pair<const IRenderFeature*, ISceneViewContent*> content[] = {
        { sky, sky }, { particleMeshes, particleMeshes }, { surfaces, surfaces }, { mesh, mesh },
        { blendedMeshes, blendedMeshes }, { particles, particles },
    };
    if (!graphics.MainRenderer.CommitStagedFeatures())
        return false;

    // A linked view draws what the main view draws, in the order the resolver
    // gave the scene's features, so that order has one owner.
    std::vector<ISceneViewContent*> ordered;
    for (const RenderPhase phase : { RenderPhase::MainColor, RenderPhase::Blended })
        for (const IRenderFeature* feature : graphics.MainRenderer.FeaturesInPhase(phase))
            for (const auto& [owner, drawn] : content)
                if (owner == feature)
                    ordered.push_back(drawn);
    linkedViews->SetContent(std::move(ordered));

    // Probe residency shares the lighting set: it swaps binding-2 slots as
    // zones stream and hands headers to extraction. Uploads only ever happen
    // after the shadow feature's Setup has created the set.
    ProbeVolumes.Setup(GpuImages{&graphics.Images}, bindings, Logging);
    return true;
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
        const ParticleBudgets budget = ReadParticleBudgets(Console);
        ParticleMeshes = ParticleMeshSourceOf(*Meshes, budget.MeshInstances);
        Extraction.ExtractParticles(*runtime, MainView(), budget.Instances, Textures, ParticleMeshes, Jobs);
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
    stats.ParticleContactMarks = update.ContactMarks;
    stats.ParticleContactMarksRefused = update.RefusedContactMarks;
    stats.ParticleEffectsPaused = update.EffectsPaused;
    stats.ParticleEffectsFar = update.EffectsFar;
    const ParticleRenderFrame& particles = MainView().Particles;
    stats.ParticleEmittersCulled = particles.EmittersCulled;
    stats.ParticlesVisible = particles.ParticlesVisible;
    stats.ParticleMeshesVisible = particles.MeshParticlesVisible;
}

RenderExtractCaches DefaultRenderPipeline::ExtractCachesFor(const World& world) const
{
    return { *Meshes,       *Materials, *MaterialSets, Textures,
             SkinnedMeshes, Skeletons,  world.TryGetResource<DecalMarks>(), world.TryGetResource<MeshTints>(),
             world.TryGetResource<MeshSweeps>() };
}

void DefaultRenderPipeline::UpdateDecalMarks(World& world, double seconds, CpuScopeTimings* scopes)
{
    DecalMarks* marks = world.TryGetResource<DecalMarks>();
    if (marks == nullptr)
        return;
    {
        CpuScopeTimer timer(scopes, CpuScope::DecalMarks);
        marks->Update({ .Entities = world,
                        .Meshes = *Meshes,
                        .Materials = *Materials,
                        .MaterialSets = *MaterialSets,
                        .SkinnedMeshes = SkinnedMeshes,
                        .Skeletons = Skeletons,
                        .Straddling = Straddling.Entries() },
                      seconds, Frames->GetRetirement());
        MarkBuffers.EnsureSlots(marks->SlotCount());
        MarkBuffers.Write(marks->NewPieces());
    }
    const DecalMarkStats& update = marks->LastUpdate();
    MarkReport.Note(update, Log);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->DecalMarkPieces = marks->LivingPieces();
    Instrumentation->Stats->DecalMarksWaiting = update.Waiting;
    Instrumentation->Stats->DecalMarksRefused = update.RefusedWaiting + update.RefusedDetailed;
}

void DefaultRenderPipeline::ExtractLinkedViews(const World& world, const StoragePartitionSet& visible,
                                               double interpolationAlpha, RenderExtent extent)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const std::span<const ResolvedLink> active = links != nullptr ? links->Active() : std::span<const ResolvedLink>{};
    const std::span<const WaitingLinkEnd> waiting =
        links != nullptr ? links->Waiting() : std::span<const WaitingLinkEnd>{};
    if (active.empty() && waiting.empty())
    {
        Extraction.EndWithoutLinkedViews(Views, LinkedViews);
    }
    else
    {
        LinkedViews.Look = ReadLinkedViewLook(Console);
        Extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = world,
                .Active = active,
                .Waiting = waiting,
                .Caches = ExtractCachesFor(world),
                .InterpolationAlpha = interpolationAlpha,
                .Extent = extent,
                .Settings = ReadLinkedViewSettings(Console),
                .Scale = static_cast<float>(ReadCVarDouble(Console, "render.linked_views.scale", 1.0)),
                .Particles = world.TryGetResource<ParticleRuntime>(),
                .ParticleBudget = ReadParticleBudgets(Console),
                .ParticleMeshes = &ParticleMeshes,
                .Jobs = Jobs,
                .Probes = &ProbeVolumes,
                .Straddling = &Straddling,
                .Visible = &visible,
                .MaxLightImages = ReadMaxLightImages(Console),
                .MaxShadowedLightImages = ReadMaxShadowedLightImages(Console),
                .Outlines = &Outlines,
            },
            Views, LinkedViews, SkinnedPoses.get());
    }

    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    const LightImageCounts& images = Extraction.LightImagesExtracted();
    Instrumentation->Stats->LightImageCandidates = images.Candidates;
    Instrumentation->Stats->LightImagesPacked = images.Packed;
    Instrumentation->Stats->LightImagesDropped = images.Dropped();
    Instrumentation->Stats->LinkedOpeningsClosed = Extraction.OpeningsClosed();
    for (const RenderViewFrame& view : Views.Linked())
        Instrumentation->Stats->ParticlesDroppedFromLinkedViews +=
            view.Particles.ParticlesOverBudget + view.Particles.MeshParticlesOverBudget;
}

void DefaultRenderPipeline::AssignShadowSlots()
{
    RenderViewFrame& main = MainView();
    const ShadowResidencyBudgets budgets = EngineConsoleBuiltins::ReadShadowResidencyBudgets(Console);
    if (Views.Linked().empty() && main.LightImageShadowRequests.empty())
    {
        Residency.Update(main.SpotShadowRequests, main.PointShadowRequests, CasterEvents, budgets);
        Residency.ApplyGrants(main.Lights);
    }
    else
    {
        ShadowRequests.Merge(main, Views.Linked(), ReadMaxShadowedLightImages(Console));
        Residency.Update(ShadowRequests.Spot(), ShadowRequests.Point(), CasterEvents, budgets,
                         ShadowRequests.LightImages());
        ShadowRequests.ApplyGrants(Residency, main);
        for (RenderViewFrame& view : Views.Linked())
            ShadowRequests.ApplyGrants(Residency, view);
    }
    const LightImageShadowReport report = ShadowRequests.FinishFrame(Residency);
    ReportLightImageShadows(report);
}

void DefaultRenderPipeline::ReportLightImageShadows(const LightImageShadowReport& report)
{
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
    {
        Instrumentation->Stats->LightImageShadows = report.Shadowed;
        Instrumentation->Stats->LightImageShadowsDenied = report.Unshadowed();
    }
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Lights carried through links drawn without their shadow: {} of {} this frame, past "
                  "render.light_images.max_shadowed or for want of a shadow tile; counting until none are",
                  report.Unshadowed(), report.Wanted);
    if (report.Ended.has_value())
        Log->Info("Lights carried through links all have their shadows again after {} frames without {} in all",
                  report.Ended->Periods, report.Ended->Failures);
}

void DefaultRenderPipeline::ExtractReflections(const World& world, const StoragePartitionSet& visible, float seconds)
{
    RenderViewFrame& main = MainView();
    ReflectionExtraction.Extract(
        ReflectionCaptureInputs{
            .Entities = world,
            .Visible = visible,
            .Caches = RenderExtractCaches{ *Meshes, *Materials, *MaterialSets, Textures },
            .Main = main,
            .Shadows = Residency,
            .Probes = &ProbeVolumes,
            .FacesPerFrame = ReadReflectionFacesPerFrame(Console),
            .Seconds = seconds,
        },
        Reflections);

    ReflectionExtraction.AppendPictured(visible, Reflections.Schedule, ViewDrawn::AfterTheJob, main.Lights);
    const std::span<RenderViewFrame> linked = Views.Linked();
    for (std::size_t slot = 0; slot < linked.size(); ++slot)
        ReflectionExtraction.AppendPictured(Extraction.PartitionsOf(slot), Reflections.Schedule,
                                            ViewDrawn::BeforeTheJob, linked[slot].Lights);

    ReportVolumesWithoutCube(Reflections.Schedule.VolumesWithoutSlot());
}

void DefaultRenderPipeline::ReportVolumesWithoutCube(std::uint32_t volumes)
{
    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
        Instrumentation->Stats->ReflectionVolumesWithoutCube = volumes;
    const RepeatedFailureLog::Report report = VolumesWithoutCubeLog.EndPeriod(volumes);
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Reflection volumes without a picture: {} past the {} nearest the camera; counting until none are",
                  volumes, kMaxReflectionCubes);
    if (report.Ended.has_value())
        Log->Info("Every reflection volume has a picture again after {} frames", report.Ended->Periods);
}

void DefaultRenderPipeline::PublishEmptyFrameOutputs()
{
    Views.Reset();
    LinkedViews.BeginFrame();
    Reflections.BeginFrame();
    Ripples.Clear();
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

    if (Frames == nullptr)
        return;
    const VkExtent2D swapchainExtent = Frames->PrimarySwapchain().GetExtent();
    const RenderExtent extent{ swapchainExtent.width, swapchainExtent.height };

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
    main.DirectionProjection = main.Camera.Projection;
    ExtractOutlines(world, Outlines, ctx.PixelsPerDp);

    CpuScopeTimings* scopes =
        Instrumentation != nullptr ? Instrumentation->CpuScopes : nullptr;

    {
        CpuScopeTimer timer(scopes, CpuScope::Extraction);
        Straddling.Build(world, ActiveLinksOf(world), ctx.Partitions, ExtractCachesFor(world), ctx.Presentation.Alpha);
    }
    UpdateDecalMarks(world, ctx.Presentation.SimulationSeconds, scopes);
    {
        CpuScopeTimer timer(scopes, CpuScope::Extraction);
        Extraction.ExtractQueue(world, ctx.Partitions, ExtractCachesFor(world), ctx.Presentation.Alpha, main,
                                SkinnedPoses.get(), Outlines.IsEmpty() ? nullptr : &Outlines, &Straddling);
        Outlines.Finish(main.Camera.ViewProjection);
    }

    ExtractParticles(world, scopes);

    {
        CpuScopeTimer timer(scopes, CpuScope::LightSelection);
        // On before the tunables read, which defaults to the current value: the
        // empty frame's cleared flag would otherwise latch the sky off.
        main.Lights.SkyEnabled = true;
        ApplyRendererTunables(Console, main.Lights);
        main.CopiesSceneColor = ReadCVarBool(Console, "render.refraction", true);
        main.MirrorsSceneOnScreen = ReadCVarBool(Console, "render.reflections.on_screen", true);
        main.PolishedMirrorsSceneOnScreen = ReadCVarBool(Console, "render.reflections.polished_on_screen", true);
        Extraction.ExtractLights(world, ctx.Partitions, main, &ProbeVolumes);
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
    RippleExtraction.Extract(world, ctx.Partitions, *Meshes, Views, Ripples);

    {
        CpuScopeTimer timer(scopes, CpuScope::ShadowGather);
        const bool wantsCasterEvents = Residency.HasOnChangeSlots();
        ShadowCasterExtractor.Extract(
            world, ctx.Partitions, *Meshes, *Materials, *MaterialSets,
            ShadowCasters, wantsCasterEvents, ctx.Presentation.Alpha, &Straddling);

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
        AssignShadowSlots();
    }

    {
        CpuScopeTimer timer(scopes, CpuScope::ReflectionExtraction);
        ExtractReflections(world, ctx.Partitions, ctx.Runtime.GetCurrentFrame().WallTime.UnscaledDt);
    }

    if (Instrumentation != nullptr && Instrumentation->Stats != nullptr)
        PublishExtractionStats(*Instrumentation->Stats);

    ExtractDebugLines(world, DebugLines);
    if (PostEffects != nullptr)
    {
        ExtractPostEffects(world, presented.Camera, *PostEffects, ctx.Runtime.GetCurrentFrame().WallTime.Elapsed,
                           PostEffectsThisFrame);
        PostEffectsThisFrame.Projection = presented.ProjectionMatrix;
    }

    if (Log != nullptr)
    {
        // Filling the cap exactly drops nothing; only candidates beyond it do.
        const std::uint32_t dropped = main.LightCounts.DroppedAtCap();
        if (dropped > 0 && LightCapLog.Record(dropped))
            Log->Warn("Light cap ({}) reached; {} light(s) dropped this frame",
                      kMaxForwardLights, dropped);
        if (const auto ended = LightCapLog.EndPeriod())
            Log->Warn("Lights are within the cap again after {} frames over it", ended->Periods);
    }

}
