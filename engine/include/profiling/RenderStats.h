#pragma once

#include <graphics/GpuFrameScratch.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// One frame's renderer counters. Reset by the mode latch at the top of the
// extract phase and filled by the subsystem that owns each number: extraction
// and residency publish from the render pipeline, passes publish their
// pass-local totals at pass exit, the renderer publishes frame-service
// numbers at frame end. Plain integers written on one thread; every field
// has a live producer (fields for systems that do not exist yet are added
// with those systems, and the capture schema version moves with them).
struct RenderStats
{
    // Monotonic frame index, for correlating capture records.
    std::uint64_t FrameIndex = 0;

    // Forward opaque pass.
    std::uint32_t VisibleObjects = 0;
    std::uint32_t DrawCalls = 0;
    std::uint32_t SubmittedTriangles = 0;
    std::uint32_t PipelineSwitches = 0;
    std::uint32_t MaterialSwitches = 0;
    // Instances the pass wanted to draw but could not, because the frame
    // scratch could not carry them. Nonzero means the frame is missing
    // geometry it was asked to render.
    std::uint32_t InstancesDropped = 0;
    // Decals left undrawn for the same reason, linked views' included.
    std::uint32_t DecalsDropped = 0;

    // Skinning. Every visible instance is in exactly one of the first five;
    // PosedBuffers and PosedBufferBytes are what live instances hold.
    std::uint32_t SkinnedFirstPose = 0;
    std::uint32_t SkinnedRefreshed = 0;
    std::uint32_t SkinnedHeld = 0;
    std::uint32_t SkinnedAwaitingFirstPose = 0;
    std::uint32_t SkinnedBindFallback = 0;
    std::uint32_t SkinnedPoseFailures = 0;
    std::uint32_t PosedBuffers = 0;
    std::uint64_t PosedBufferBytes = 0;

    // Light extraction.
    std::uint32_t LightsVisible = 0;
    std::uint32_t LightsDroppedAtCap = 0;
    std::uint32_t ShadowCastingLights = 0;

    // Shadow residency and depth pass. Views and slot counters aggregate
    // both pools; a point face is one view and a point cube is one slot.
    std::uint32_t ShadowViewsRendered = 0;
    std::uint32_t PointShadowFacesRendered = 0;
    std::uint32_t ShadowCasterDraws = 0;
    // Frustum tests performed across every rendered view, and the casters
    // that survived them. Tested grows with casters x views; the ratio of
    // the two is what says whether culling is doing any work.
    std::uint32_t ShadowCastersTested = 0;
    std::uint32_t ShadowCastersVisible = 0;
    // Casters the frame scratch could not carry into any view.
    std::uint32_t ShadowCastersDropped = 0;
    // Instanced shadow draws. Compared against ShadowCasterDraws this says
    // whether batching is collapsing casters or drawing them one at a time.
    std::uint32_t ShadowInstanceRuns = 0;
    std::uint32_t ShadowSlotsHeld = 0;
    std::uint32_t ShadowCacheHits = 0;
    std::uint32_t ShadowRequestsDenied = 0;
    std::uint32_t AtlasTiles1024 = 0;
    std::uint32_t AtlasTiles512 = 0;
    std::uint32_t AtlasTiles256 = 0;
    std::uint32_t PointShadowCubesHeld = 0;
    std::uint64_t ShadowTileBytes = 0;
    std::uint32_t CasterDiffEvents = 0;

    // Authored UI, summed across every surface drawn this frame. Separate from
    // the forward pass's counters because they answer a different question: the
    // scene's draws scale with what is visible in the world, and these scale
    // with what documents are open.
    std::uint32_t UiDrawCalls = 0;
    std::uint32_t UiTriangles = 0;
    // Generated textures materialized this frame -- font atlases, decorator
    // images. Steady state is zero; a number that stays nonzero frame after
    // frame is a document re-minting what it already had.
    std::uint32_t UiTextureUploads = 0;
    std::uint64_t UiTextureUploadBytes = 0;

    // Particles. The first group is the runtime's (docs/particles/runtime.md):
    // what lives and what the last update spawned, retired and refused. Refused
    // is overload -- the pool, the effect limit or the request limit full.
    std::uint32_t ParticlesLive = 0;
    std::uint32_t ParticleCapacity = 0;
    std::uint64_t ParticleMemoryBytes = 0;
    std::uint32_t ParticleEffectsActive = 0;
    std::uint32_t ParticleEmittersActive = 0;
    std::uint32_t ParticlesSpawned = 0;
    std::uint32_t ParticlesExpired = 0;
    std::uint32_t ParticlesRefused = 0;
    std::uint32_t ParticleEffectsRefused = 0;
    // Cosmetic collision: rays cast, particles that needed a ray past the budget
    // (an intended refusal; DestroyedOutOfRays of them disappeared), contacts,
    // and the effects and marks contacts requested and were refused.
    std::uint32_t ParticleRaysCast = 0;
    std::uint32_t ParticleRaysRefused = 0;
    std::uint32_t ParticlesDestroyedOutOfRays = 0;
    std::uint32_t ParticleCollisions = 0;
    std::uint32_t ParticleContactEffects = 0;
    std::uint32_t ParticleContactEffectsRefused = 0;
    std::uint32_t ParticleContactMarks = 0;
    std::uint32_t ParticleContactMarksRefused = 0;
    // Level of detail: anchored effects not stepped because nothing they hold
    // or could spawn was in view, and those emitting their far rate.
    std::uint32_t ParticleEffectsPaused = 0;
    std::uint32_t ParticleEffectsFar = 0;
    // What the frame drew of them. Culled emitters were wholly off screen;
    // Visible is after culling; Visible minus Drawn is what the instance budget
    // and the scratch grant dropped.
    std::uint32_t ParticleEmittersCulled = 0;
    std::uint32_t ParticlesVisible = 0;
    std::uint32_t ParticlesDrawn = 0;
    std::uint32_t ParticleDrawCalls = 0;
    std::uint64_t ParticleUploadBytes = 0;
    // The same for mesh particles, which have their own budget and stream.
    std::uint32_t ParticleMeshesVisible = 0;
    std::uint32_t ParticleMeshesDrawn = 0;
    std::uint32_t ParticleMeshDrawCalls = 0;
    std::uint64_t ParticleMeshUploadBytes = 0;

    // Marks play has left: pieces alive, whether seen or not, marks waiting to land, and marks refused this frame.
    std::uint32_t DecalMarkPieces = 0;
    std::uint32_t DecalMarksWaiting = 0;
    std::uint32_t DecalMarksRefused = 0;

    // Linked views; what each counts is in docs/renderer/linked-views.md,
    // "Counters". Queue items and draw calls are totals over the views drawn.
    std::uint32_t LinkedViewsRequested = 0;
    std::uint32_t LinkedViewsDrawn = 0;
    std::uint32_t LinkedViewsDropped = 0;
    // Apertures drawn flat for lying past render.linked_views.max_depth, or covering
    // less than its area floor; not drops.
    std::uint32_t LinkedViewsDepthLimited = 0;
    std::uint32_t LinkedViewsBelowArea = 0;
    // Openings left closed, their wall drawn whole, for lying past the cuts a view holds.
    std::uint32_t LinkedOpeningsClosed = 0;
    // Surfaces of a frame's views that were asked for and not drawn, for want of scratch or a pipeline:
    // each leaves a hole, its wall being cut away.
    std::uint32_t LinkedSurfacesMissing = 0;
    std::uint64_t LinkedViewTargetPixels = 0;
    // The pixels the drawn views' scissors cover: what they shade, against the target pixels they hold.
    std::uint64_t LinkedViewDrawnPixels = 0;
    std::uint64_t LinkedViewTargetBytes = 0;
    std::uint32_t LinkedViewTargetsResident = 0;
    std::uint32_t LinkedViewQueueItems = 0;
    std::uint32_t LinkedViewDrawCalls = 0;
    std::uint32_t LinkedViewCompositeDraws = 0;
    std::uint32_t LinkedViewFallbackDraws = 0;
    // Particles in a linked view past what the main view left of the budget.
    std::uint32_t ParticlesDroppedFromLinkedViews = 0;

    // Pictures of rooms: docs/renderer/reflections.md, "Counters".
    std::uint32_t ReflectionVolumesWithoutCube = 0;
    std::uint32_t ReflectionFacesDrawn = 0;
    std::uint32_t ReflectionFacesPutOff = 0;

    // Lights carried through links, over every view: docs/renderer/linked-lights.md, "Counters".
    std::uint32_t LightImageCandidates = 0;
    std::uint32_t LightImagesPacked = 0;
    std::uint32_t LightImagesDropped = 0;
    // Once each however many views draw it: those drawn with a shadow, and those that wanted one and got none.
    std::uint32_t LightImageShadows = 0;
    std::uint32_t LightImageShadowsDenied = 0;

    // Baked lighting residency: probe volumes holding GPU 3D textures.
    // Zone streaming drives this up and down; a stale nonzero count after
    // an unload is a leak.
    std::uint32_t ProbeVolumesResident = 0;

    // Frame services. HighWater is the largest slice use ever reached, for
    // sizing the budget; UsedBytes is this frame alone. AllocFailures counts
    // the requests the slice could not serve and PassesSkipped the passes
    // that gave up as a result: without those two a frame that dropped its
    // scene reads as a fast frame.
    std::uint64_t ScratchHighWaterBytes = 0;
    std::uint64_t ScratchUsedBytes = 0;
    // The per-frame slice budget the two above are measured against, so a
    // capture carries the limit it was recorded under.
    std::uint64_t ScratchBytesPerFrame = 0;
    std::uint32_t ScratchAllocFailures = 0;
    std::uint32_t PassesSkipped = 0;
    // The same slice, per consumer. The aggregates above say the budget ran
    // out; these say who took it, which is the question a frame that silently
    // dropped its scene actually raises -- one slice serves skinning, shadows,
    // editor views, and the forward pass, consumed in feature order.
    std::uint64_t ScratchTagHighWaterBytes[ScratchTagCounters::kTagCount]{};
    std::uint64_t ScratchTagUsedBytes[ScratchTagCounters::kTagCount]{};
    std::uint32_t ScratchTagFailures[ScratchTagCounters::kTagCount]{};
};

// Ring of finished frames' stats, pushed once per rendered frame while the
// mode is Counters or above. The version counter proves the Off path writes
// nothing: it must not advance while the mode is Off.
class RenderStatsHistory
{
public:
    explicit RenderStatsHistory(std::size_t capacity = 512)
        : Samples(capacity)
    {
    }

    void Push(const RenderStats& sample)
    {
        if (Samples.empty())
            return;

        Samples[Head] = sample;
        Head = (Head + 1) % Samples.size();
        if (Count < Samples.size())
            ++Count;
        ++Version;
    }

    [[nodiscard]] std::size_t Size() const { return Count; }
    [[nodiscard]] std::size_t Capacity() const { return Samples.size(); }
    [[nodiscard]] std::uint64_t GetVersion() const { return Version; }

    [[nodiscard]] const RenderStats& GetChronological(std::size_t index) const
    {
        const std::size_t start = Count == Samples.size() ? Head : 0;
        return Samples[(start + index) % Samples.size()];
    }

    [[nodiscard]] const RenderStats* Latest() const
    {
        if (Count == 0 || Samples.empty())
            return nullptr;

        const std::size_t index = Head == 0 ? Samples.size() - 1 : Head - 1;
        return &Samples[index];
    }

private:
    std::vector<RenderStats> Samples;
    std::size_t Head = 0;
    std::size_t Count = 0;
    std::uint64_t Version = 0;
};
