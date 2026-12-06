#pragma once

#include <app/GameContexts.h>
#include <core/logging/LoggingProvider.h>
#include <profiling/RenderInstrumentation.h>
#include <render/extract/Camera.h>
#include <render/extract/DebugLineExtraction.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/ParticleExtraction.h>
#include <render/MaterialCache.h>
#include <render/OutputTransformParams.h>
#include <render/outline/OutlineFrame.h>
#include <render/post/PostEffectContributions.h>
#include <render/MaterialSetCache.h>
#include <render/ProbeVolumeSet.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/LinkedViewFrame.h>
#include <render/LinkedViewSelection.h>
#include <render/RenderViewFrame.h>
#include <render/ViewShadowRequests.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/ShadowCasterSet.h>
#include <render/ShadowResidency.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <array>
#include <vector>

struct GraphicsServices;
class ConsoleRegistry;
class CpuScopeTimings;
class JobSystem;
class ParticleRuntime;
class PhysicsWorld;
class StoragePartitionSet;
class VulkanSwapchainService;

// The particles drawn per frame unless render.particles.max_instances says otherwise:
// 2 MiB of instance data, within the default frame scratch slice.
inline constexpr std::uint32_t kDefaultParticleInstanceBudget = 65536;
// Mesh particles drawn per frame unless render.particles.max_mesh_instances says
// otherwise: 512 KiB of instance data beside the 2 MiB above, and each instance
// costs its mesh's vertices.
inline constexpr std::uint32_t kDefaultParticleMeshInstanceBudget = 16384;

//=============================================================================
// DefaultRenderPipeline
//
// Collects the engine's built-in render state and extraction behavior. Bridges
// scene data, asset stores, renderer configuration, and render features into
// the render queue and light set the registered features draw from.
//=============================================================================
class DefaultRenderPipeline
{
public:
    explicit DefaultRenderPipeline(LoggingProvider* logging = nullptr,
                                   const ConsoleRegistry* console = nullptr);

    [[nodiscard]] RenderQueue& GetRenderQueue() { return MainView().Queue; }
    [[nodiscard]] const RenderQueue& GetRenderQueue() const { return MainView().Queue; }

    [[nodiscard]] CameraRenderData& GetCameraData() { return MainView().Camera; }
    [[nodiscard]] const CameraRenderData& GetCameraData() const { return MainView().Camera; }

    // Without `skeletons`, skinned instances render at bind pose.
    void SetAssetStores(StaticMeshCache& meshes, MaterialCache& materials,
                        MaterialSetCache& materialSets,
                        TextureCache* textures = nullptr,
                        const SkinnedMeshCache* skinnedMeshes = nullptr,
                        const SkeletonCache* skeletons = nullptr);
    bool AddMeshRenderFeature(GraphicsServices& graphics);
    void ExtractRender(RenderExtractContext& ctx);
    // Chooses the frame's linked views and extracts each into the next record;
    // a world with no resolved links reads nothing else. `visible` is the frame's
    // drawn partitions, whose level collision can hide an aperture.
    void ExtractLinkedViews(const World& world, double interpolationAlpha, RenderExtent extent,
                            const StoragePartitionSet& visible);
    [[nodiscard]] std::size_t ViewCount() const { return ActiveViewCount; }

    // The engine's instrumentation bundle; extraction publishes its frame
    // counters through it while the mode is Counters or above.
    // Before AddMeshRenderFeature: the catalog the effect chain runs from.
    void SetPostEffectCatalog(const PostEffectCatalog* catalog) { PostEffects = catalog; }
    // The frame lane extraction may write particle records across; none keeps it serial.
    void SetJobs(JobSystem* jobs) { Jobs = jobs; }
    // The level collision linked view ranking reads on the frame thread; none ranks without occlusion.
    void SetPhysics(const PhysicsWorld* physics) { Physics = physics; }

    void SetInstrumentation(const RenderInstrumentation* instrumentation)
    {
        Instrumentation = instrumentation;
    }

    // Marks every cached shadow slot for re-render (the
    // render.shadow.invalidate console command).
    void InvalidateShadows() { Residency.InvalidateAll(); }

    // Baked irradiance-probe residency. Hosts feed decoded .sprobe payloads
    // in at zone finalize; extraction appends the resident headers each frame.
    [[nodiscard]] ProbeVolumeSet& GetProbeVolumes() { return ProbeVolumes; }

private:
    [[nodiscard]] RenderViewFrame& MainView() { return Views[kMainRenderView]; }
    [[nodiscard]] const RenderViewFrame& MainView() const { return Views[kMainRenderView]; }

    void PublishExtractionStats(RenderStats& stats) const;
    void ExtractParticles(const World& world, CpuScopeTimings* scopes);

    // Empties every per-frame collection the features read. Runs before any
    // path that can abandon extraction, so a frame that cannot extract
    // publishes an empty frame rather than last frame's: the features run
    // unconditionally and would otherwise re-record a stale shadow schedule
    // and re-dispatch stale skinning against a camera that no longer exists.
    void PublishEmptyFrameOutputs();

    // The frame's views; the main view is first. A feature drawing a view binds
    // its record, whose address is fixed for the pipeline's life.
    std::array<RenderViewFrame, kMaxRenderViews> Views;
    // The main view, then this frame's linked views.
    std::size_t ActiveViewCount = 1;
    std::span<RenderViewFrame> FrameViews{ Views.data(), 1 };
    // Records any frame since the last reset filled.
    std::size_t RecordsInUse = kMaxRenderViews;
    LinkedViewFrame LinkedViews;
    ViewShadowRequests ShadowRequests;
    ParticleMeshSource ParticleMeshes;
    OutputTransformParams Output;
    const PostEffectCatalog* PostEffects = nullptr;
    PostEffectFrame PostEffectsThisFrame;
    OutlineFrame Outlines;
    // The frame's skinned instances and their palettes. Extraction fills it,
    // the Offscreen pose feature poses them, the mesh feature draws them; the
    // shared pointer is the channel between the two features.
    std::shared_ptr<SkinnedPoseFrameData> SkinnedPoses;
    ProbeVolumeSet ProbeVolumes;
    ShadowCasterSet ShadowCasters;
    ShadowResidency Residency;
    ShadowCasterDiff CasterDiff;
    std::vector<ShadowCasterEvent> CasterEvents;
    // Whether last frame built the per-entity record table. A frame that did
    // not leaves the diff's retained table older than the gap, so the next one
    // that does must reseed rather than emit.
    bool CasterRecordsWereBuilt = false;
    DebugLineFrame DebugLines;
    StaticMeshCache* Meshes = nullptr;
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    const SkeletonCache* Skeletons = nullptr;
    MaterialCache* Materials = nullptr;
    MaterialSetCache* MaterialSets = nullptr;
    TextureCache* Textures = nullptr;
    Logger* Log = nullptr;
    LoggingProvider* Logging = nullptr;
    const ConsoleRegistry* Console = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    JobSystem* Jobs = nullptr;
    const PhysicsWorld* Physics = nullptr;
    bool LightCapWarned = false;
    VulkanSwapchainService* Swapchain = nullptr;

    ShadowCasterExtractionSystem ShadowCasterExtractor;
    RenderViewExtraction Extraction;
};
