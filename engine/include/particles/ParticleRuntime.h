#pragma once

#include <assets/data/DataAssetHandle.h>
#include <core/assets/AssetLease.h>
#include <core/handle/Handle.h>
#include <core/handle/HandlePool.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Frustum.h>
#include <math/geometry/3d/Transform3d.h>
#include <particles/ParticleAnchorPolicy.h>
#include <particles/ParticleBlockPool.h>
#include <particles/ParticleEffect.h>
#include <render/decal_marks/DecalMarkDefinition.h>
#include <world/GravityFrame.h>
#include <world/WorldGravity.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionIds.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <span>
#include <vector>

class DataAssetCache;
class JobSystem;
class LocalCollisionSets;
class PhysicsQueries;
struct ParticleStepContacts;

using ParticleEffectHandle = Handle<struct ParticleEffectInstanceTag>;

// Fixed when the runtime is built. Every limit refuses past itself and counts
// what it refused (docs/particles/runtime.md, "Limits").
struct ParticleLimits
{
    std::uint32_t Particles = 65536;
    std::uint32_t BlockSize = 32;
    std::uint32_t Effects = 1024;
    std::uint32_t SpawnRequests = 256;
};

// A contact effect's own contact effects are this deep at most.
inline constexpr std::uint8_t kMaxParticleEffectDepth = 2;
// Linked states one effect instance holds at most (docs/particles/runtime.md,
// "Through a link"): a particle that would need another expires at the aperture.
inline constexpr std::uint32_t kMaxLinkedParticleStates = 4;
inline constexpr std::uint32_t kNoLinkedStates = 0xFFFFFFFFu;

struct ParticleSettings
{
    // The most one update advances; time past it is dropped, not caught up.
    float MaxStepSeconds = 0.1f;
    // Every colliding emitter's rays in one update together: about 0.7 ms of
    // queries on the benchmark machine (docs/particles/runtime.md, "Benchmarks").
    std::uint32_t MaxCollisionRays = 1024;
    // Contact effects one update may request.
    std::uint32_t MaxContactEffects = 32;
    // Contact marks one update may leave. Most are one piece, of the kMostNewDecalPieces (64) that may land in a frame.
    std::uint32_t MaxContactMarks = 32;
    // Lets an anchored instance whose policy says so pause while it cannot be seen.
    bool PauseUnseen = true;
    // Multiplies every effect's far distance; zero turns far emission off.
    float FarDistanceScale = 1.0f;
};

// A camera the frame's particles are drawn for, as extraction will cull them.
struct ParticleViewer
{
    Frustum View;
    Vec3d Position = Vec3d::Zero();
};

// What the world around the particles is this update: read, never kept.
struct ParticleEnvironment
{
    // What colliding emitters strike; with none, nothing collides.
    const PhysicsQueries* Collision = nullptr;
    // The World's. Each state of particles falls that hard, down by its own gravity frame.
    ::Gravity Gravity{};
    // The air's velocity in world space, m/s.
    Vec3d Wind = Vec3d::Zero();
    // Every camera the frame draws particles for, the main one first. With none,
    // every instance is seen and none emits less for distance.
    std::span<const ParticleViewer> Viewers{};
    // The frame lane the step may move particles across; with none, or too
    // little wander to repay a dispatch, it moves them on the calling thread.
    JobSystem* Jobs = nullptr;
    // The World's active links: a world-space particle that reaches an aperture
    // from in front goes on from the other. With none, nothing crosses.
    std::span<const ResolvedLink> Links{};
    // What a colliding particle meets at an aperture: the wall it is set on is open across it.
    const LocalCollisionSets* LocalCollision = nullptr;
};

// The box particles moved this update reach, grown a particle at a time.
struct ParticleMovedBounds
{
    Vec3d Lowest = Vec3d(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                         std::numeric_limits<float>::max());
    Vec3d Highest = Vec3d(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                          std::numeric_limits<float>::lowest());
};

// Who keeps an instance going, and so what ends it (docs/particles/runtime.md,
// "Instance kinds").
enum class ParticleInstanceKind : std::uint8_t
{
    // Ends when its emission has finished and its last particle expired. Started at
    // a point, or following an anchor when it has one.
    Transient,
    // Follows an entity while a lease holds it.
    Held,
    // Follows the entity whose ParticleEmitterComponent placed it.
    Placed,
};

enum class ParticleEmission : std::uint8_t
{
    Playing,
    // Spawns nothing and its emitters' clocks hold still; particles live on.
    Suspended,
    // Spawns nothing ever again.
    Stopped,
};

// Whether an instance's update steps it (docs/particles/runtime.md, "Level of detail").
enum class ParticleActivity : std::uint8_t
{
    Stepping,
    // Nothing it holds or could spawn is in view, and its policy pauses it:
    // its particles neither move nor age and its emitters' clocks hold.
    Paused,
};

// What an anchored instance follows: an entity's drawn pose, or the pose of a
// socket of its rig, composed with an offset.
struct ParticleAnchor
{
    EntityId Entity{};
    std::string Socket{};
    Transform3f Offset{};
    // Where on the entity, from its origin, it plays while the entity has no such
    // socket; with none, it is hidden then.
    std::optional<Vec3d> WithoutSocket{};

    friend bool operator==(const ParticleAnchor&, const ParticleAnchor&) = default;
};

struct ParticleSpawnRequest
{
    DataAssetHandle Effect;
    Vec3d Point = Vec3d::Zero();
    // Zero: the up of its GravityFrame.
    Vec3d Normal = Vec3d::Up();
    std::uint64_t Seed = 0;
    // Above 0 and at most 1: it only shrinks, as every bound is taken at the authored size.
    float Scale = 1.0f;
    // Linear, multiplying what each emitter's colour over life gives.
    Vec3d Color = Vec3d::One();
    ParticleInstanceKind Kind = ParticleInstanceKind::Transient;
    ParticleSimulationSpace Space = ParticleSimulationSpace::World;
    ParticleEndPolicy OnRelease = ParticleEndPolicy::Expire;
    ParticleEndPolicy OnLost = ParticleEndPolicy::Expire;
    LeaseOwner Holder{};
    ParticleAnchor Anchor{};
    // An anchored one takes its anchor's instead, each time it is placed.
    ::GravityFrame GravityFrame{};
    // How many contacts led to it: zero for anything content started.
    std::uint8_t Depth = 0;
};

// A mark to leave where a particle struck.
struct ParticleContactMark
{
    DataAssetHandle Mark;
    DecalMarkPlace Place;
};

// What one update did. Refusals are overload, never authored behaviour; an
// emitter reaching its own most particles is Capped, which is.
struct ParticleUpdateStats
{
    std::uint32_t Spawned = 0;
    std::uint32_t Expired = 0;
    std::uint32_t Capped = 0;
    std::uint32_t RefusedParticles = 0;
    std::uint32_t RefusedRequests = 0;
    std::uint32_t RefusedEffects = 0;
    std::uint32_t UnresolvedEffects = 0;
    std::uint32_t EffectsStarted = 0;
    std::uint32_t EffectsRetired = 0;
    std::uint32_t EffectsRestarted = 0;
    // Anchored instances ended because their entity went.
    std::uint32_t EffectsEnded = 0;
    // A local-space start of an effect that collides, which needs world space.
    std::uint32_t RefusedLocalCollision = 0;
    std::uint32_t RaysCast = 0;
    // Particles that needed a ray when their emitter had none left: skipped or destroyed.
    std::uint32_t RaysRefused = 0;
    std::uint32_t Collisions = 0;
    std::uint32_t DestroyedOutOfRays = 0;
    std::uint32_t ContactEffects = 0;
    // Past MaxContactEffects, kMaxParticleEffectDepth, the spawn request limit, or
    // into the last quarter of the effect instances or particle blocks.
    std::uint32_t RefusedContactEffects = 0;
    std::uint32_t ContactMarks = 0;
    // Past MaxContactMarks.
    std::uint32_t RefusedContactMarks = 0;
    // Anchored instances not stepped this update because they could not be seen.
    std::uint32_t EffectsPaused = 0;
    // Anchored instances emitting their far rate this update.
    std::uint32_t EffectsFar = 0;
    std::uint32_t Crossings = 0;
    // Past kMaxLinkedParticleStates: particles expired at an aperture, anchors whose crossing laid no path
    // through it, and emitters whose particles turned with them at a jump.
    std::uint32_t RefusedCrossings = 0;
    float SteppedSeconds = 0.0f;
    float DroppedSeconds = 0.0f;
    double UpdateMilliseconds = -1.0;
    // The steps of colliding emitters, rays included; part of the update.
    double CollideMilliseconds = 0.0;
};

// One emitter of one effect instance: its clock, what it has emitted, and the
// chain of blocks holding its living particles in index order.
struct ParticleEmitterState
{
    double Age = 0.0;
    double RateCarry = 0.0;
    double DistanceCarry = 0.0;
    // Completed loop cycles.
    std::uint32_t Cycle = 0;
    std::uint32_t NextBurst = 0;
    std::uint32_t SpawnSerial = 0;
    std::uint32_t Count = 0;
    std::uint32_t Head = kNoParticleBlock;
    std::uint32_t Tail = kNoParticleBlock;
    // Its emitter jumped since the last particle it kept: the next one starts a
    // new strip, and so does a ribbon's head until then.
    bool StripBroken = false;
    // This update, its particles may reach an aperture: each is tested against the links.
    bool MeetsAperture = false;
    // Of the particles' positions, as of the last update, in the space they are stored in.
    Aabb3d Bounds = Aabb3d::Empty();
    // While links are active, at least the square of the fastest any particle it
    // holds started, arrived or was measured at when they became active, m/s.
    float FastestSquared = 0.0f;
};

// Particles of one emitter that passed through a link: in front of the far
// aperture of `Link` entered at `Entered`, as seen from where the emitter is, all
// falling the same way. It emits nothing and retires with its last particle.
struct ParticleLinkedState
{
    // Invalid for what an emitter left behind where it jumped to another gravity.
    LinkId Link{};
    DockSide Entered = DockSide::A;
    std::uint32_t Emitter = 0;
    // Both fixed when the state is made.
    ::GravityFrame GravityFrame{};
    Vec3d Axis = Vec3d::Up();
    ParticleEmitterState State;
};

// How the coming step's path runs from where it began to where its anchor is drawn.
enum class ParticleStepPath : std::uint8_t
{
    Straight,
    // The anchor's drawn pose jumped by a relocation noted for it: the step
    // finds the link it passed, or jumps.
    Relocated,
    // Up to the entry aperture, then on from the exit.
    ThroughLink,
};

struct ParticlePathPassage
{
    LinkId Link{};
    DockSide Entered = DockSide::A;
    // On the entry plane, and where the same point is on the exit plane.
    Vec3d Entry = Vec3d::Zero();
    Vec3d Exit = Vec3d::Zero();
    // Turns the far side's directions back to the near side's.
    Quatf Back = Quatf::Identity();
    // The near side's, for what is spawned there.
    GravityFrame GravityFrameBefore{};
};

// What an instance holds apart because its particles or its anchor passed a link
// (docs/particles/runtime.md, "Through a link").
struct ParticleLinkedStates
{
    // In the order they were made; world space only.
    std::uint32_t Count = 0;
    std::array<ParticleLinkedState, kMaxLinkedParticleStates> States{};
    // Read while its step's path is ThroughLink.
    ParticlePathPassage Passage;
};

// Where an instance's emitters are and which way they face, in world space.
// Read by every step, so a source that moves an instance writes it here.
// Rotation places local-space particles; Axis is the direction a cone faces.
struct ParticleEmitterFrame
{
    Vec3d Origin = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();
    Vec3d Axis = Vec3d::Up();
    // Of the particles in its emitters' own states; a linked state has its own.
    ::GravityFrame GravityFrame{};
};

struct ParticleEffectInstance
{
    std::uint32_t EffectSlot = 0;
    std::uint64_t Seed = 0;
    // Of where its particles start, how fast they leave and how large they are.
    float Scale = 1.0f;
    Vec3d Color = Vec3d::One();
    ParticleInstanceKind Kind = ParticleInstanceKind::Transient;
    ParticleSimulationSpace Space = ParticleSimulationSpace::World;
    ParticleEmission Emission = ParticleEmission::Playing;
    ParticleActivity Activity = ParticleActivity::Stepping;
    ParticleEndPolicy OnRelease = ParticleEndPolicy::Expire;
    ParticleEndPolicy OnLost = ParticleEndPolicy::Expire;
    std::uint8_t Depth = 0;
    LeaseOwner Holder;
    ParticleAnchor Anchor;
    // The serial of the anchor's drawn pose when it was last placed (PresentationSample).
    std::uint32_t AnchorSerial = 0;
    // The update an anchored instance was last placed in; one that was not
    // placed in the current update is hidden.
    std::uint64_t PlacedIn = 0;
    ParticleEmitterFrame Frame;
    // Where the origin was when the coming step began; equal to it across a jump.
    Vec3d StepFrom = Vec3d::Zero();
    ParticleStepPath Path = ParticleStepPath::Straight;
    // Set by FindApertures while links are active: a state meets an aperture, or it holds linked states.
    bool StepsLinks = false;
    // Started this update: its first step is of zero length.
    bool Fresh = true;
    // Scales its rate and distance emission: its effect's far rate while past its far distance.
    float EmissionScale = 1.0f;
    std::uint32_t EmitterCount = 0;
    // Its entry in the runtime's linked states, or kNoLinkedStates.
    std::uint32_t Linked = kNoLinkedStates;
    std::array<ParticleEmitterState, kMaxParticleEmitters> Emitters{};
};

// One emitter as extraction reads it.
struct ParticleEmitterView
{
    const ParticleEmitterDefinition& Definition;
    const ParticleEmitterState& State;
    const ::GravityFrame& GravityFrame;
    // The way the effect faces, where these particles are.
    const Vec3d& Axis;
    std::uint32_t EffectSlot = 0;
    // Changes whenever the slot holds a different compiled effect.
    std::uint32_t EffectSerial = 0;
    std::uint32_t Emitter = 0;
    // Its particles' size, of what the emitter authored.
    float Scale = 1.0f;
    // Multiplies the colour its emitter authored.
    Vec3d Color = Vec3d::One();
    // Where local-space particles are placed from; null for world space.
    const ParticleEmitterFrame* Local = nullptr;
    // Where a ribbon ends, in world space: its emitter, while it still emits.
    const Vec3d* Head = nullptr;
};

// A World resource on a machine that presents, never replicated or saved: every
// living particle and the effect instances that own them. A frame is Admit,
// ParticleAnchoring::Place, then Advance; see docs/particles/runtime.md.
class ParticleRuntime
{
public:
    // Fewest wandering particles moved across workers in one update: their
    // wander is what repays a dispatch (docs/particles/runtime.md, "Workers").
    static constexpr std::uint32_t kParallelWanderers = 32768;
    // Particles one move job takes at most.
    static constexpr std::uint32_t kParticlesPerMoveJob = 4096;

    explicit ParticleRuntime(const ParticleLimits& limits = {});
    ~ParticleRuntime();

    ParticleRuntime(const ParticleRuntime&) = delete;
    ParticleRuntime& operator=(const ParticleRuntime&) = delete;

    ParticleSettings Settings;

    // False when this frame's requests are already at the limit. `effect` keeps the request's effect loaded until it
    // starts, for a caller that does not.
    [[nodiscard]] bool Enqueue(const ParticleSpawnRequest& request, AssetLease effect = {});

    // Admit, then Advance: a frame with no anchored instance to place.
    void Update(DataAssetCache& effects, double seconds, const ParticleEnvironment& environment = {});
    // Begins a frame: starts the queued requests. `effects` resolves them and is
    // read, never waited on.
    void Admit(DataAssetCache& effects);
    // Ends a frame: advances by `seconds` of presentation time, at most
    // Settings.MaxStepSeconds, and retires what has finished. Contact effects
    // are queued as spawn requests, started by the next Admit.
    void Advance(DataAssetCache& effects, double seconds, const ParticleEnvironment& environment = {});

    // Starts an instance now; invalid, and counted, when it cannot.
    ParticleEffectHandle Start(DataAssetCache& effects, const ParticleSpawnRequest& request);

    // Where an anchored instance is drawn this frame, and the serial of the pose
    // it is drawn from. Discontinuous when the serial changed, or when it was
    // not placed in the frame before, unless a relocation noted for that serial
    // carries the step's path through a link.
    void Place(ParticleEffectHandle effect, const ParticleEmitterFrame& frame, std::uint32_t serial);
    // A relocation of the root of `effect`'s anchor in this frame: the serial it
    // left and the mapping it went through.
    void NoteRelocation(ParticleEffectHandle effect, std::uint32_t serial, const Transform3f& mapping);
    void SetSuspended(ParticleEffectHandle effect, bool suspended);
    // Of every particle it holds, those already spawned too.
    void SetColor(ParticleEffectHandle effect, const Vec3d& color);
    // Ends an anchored instance by `policy`; it follows nothing afterwards.
    void End(ParticleEffectHandle effect, ParticleEndPolicy policy);
    // How an anchored instance ends when what it is on has gone.
    [[nodiscard]] ParticleEndPolicy LossPolicyOf(const ParticleEffectInstance& instance) const;
    // Ends what `holder` holds, by each instance's release policy or, where its anchor has gone from
    // `world`, its loss policy, and drops its requests not yet admitted. The number ended or dropped.
    std::size_t Release(const LeaseOwner& holder, const World& world);
    // A held instance or queued request of `holder` started with every argument `request` names.
    [[nodiscard]] bool Holds(const LeaseOwner& holder, const ParticleSpawnRequest& request) const;
    [[nodiscard]] ParticleEffectHandle PlacedBy(EntityId entity) const;

    // Ends an instance and frees its particles at once. False for a stale handle.
    bool Destroy(ParticleEffectHandle effect);
    void Clear();

    [[nodiscard]] bool Contains(ParticleEffectHandle effect) const { return Instances.Contains(effect); }
    [[nodiscard]] const ParticleEffectInstance* Find(ParticleEffectHandle effect) const { return Instances.Find(effect); }
    [[nodiscard]] DataAssetHandle EffectOf(const ParticleEffectInstance& instance) const
    {
        return Effects[instance.EffectSlot].Asset;
    }
    // Moved each frame by whoever places it: a held or placed instance, and a one-shot
    // that follows an entity. A one-shot at a point stays where it started.
    [[nodiscard]] static bool IsPlacedEachFrame(const ParticleEffectInstance& instance)
    {
        return instance.Kind != ParticleInstanceKind::Transient || instance.Anchor.Entity.IsValid();
    }
    // Placed in this frame; a one-shot at a point always is.
    [[nodiscard]] bool IsPresented(const ParticleEffectInstance& instance) const
    {
        return !IsPlacedEachFrame(instance) || instance.PlacedIn == FrameSerial;
    }
    // Placed in this frame or the one before.
    [[nodiscard]] bool WasPresented(const ParticleEffectInstance& instance) const
    {
        return IsPresented(instance) || instance.PlacedIn + 1 == FrameSerial;
    }
    // The states its particles that passed a link went on in; empty for most.
    [[nodiscard]] std::span<const ParticleLinkedState> LinkedStatesOf(const ParticleEffectInstance& instance) const
    {
        if (instance.Linked == kNoLinkedStates)
            return {};
        const ParticleLinkedStates& linked = LinkedTable[instance.Linked];
        return { linked.States.data(), linked.Count };
    }
    // The instances started since the last Admit began, in start order.
    [[nodiscard]] const std::vector<ParticleEffectHandle>& Started() const { return StartedThisFrame; }

    template <typename Fn>
    void ForEachAnchored(Fn&& visit) const
    {
        Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
            if (IsPlacedEachFrame(instance))
                visit(handle, instance);
        });
    }

    // Every emitter holding particles that are drawn this frame: local-space
    // particles of a hidden anchor are not.
    template <typename Fn>
    void ForEachEmitter(Fn&& visit) const
    {
        const bool linked = HoldsLinkedStates();
        Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
            const bool local = instance.Space == ParticleSimulationSpace::Local;
            if (local && !IsPresented(instance))
                return;
            const EffectSlot& slot = Effects[instance.EffectSlot];
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                if (instance.Emitters[emitter].Count > 0)
                    visit(ParticleEmitterView{ slot.Effect->Emitters[emitter], instance.Emitters[emitter],
                                               instance.Frame.GravityFrame, instance.Frame.Axis, instance.EffectSlot, slot.Serial,
                                               emitter, instance.Scale, instance.Color, local ? &instance.Frame : nullptr,
                                               RibbonHeadOf(instance, emitter) });
            if (linked) [[unlikely]]
                for (const ParticleLinkedState& state : LinkedStatesOf(instance))
                    if (state.State.Count > 0)
                        visit(ParticleEmitterView{ slot.Effect->Emitters[state.Emitter], state.State,
                                                   state.GravityFrame, state.Axis, instance.EffectSlot, slot.Serial, state.Emitter,
                                                   instance.Scale, instance.Color, nullptr, nullptr });
        });
    }

    // The particles of one emitter, a block at a time: (first index, count).
    template <typename Fn>
    void ForEachRun(const ParticleEmitterState& emitter, Fn&& visit) const
    {
        std::uint32_t remaining = emitter.Count;
        for (std::uint32_t block = emitter.Head; block != kNoParticleBlock && remaining > 0;
             block = Pool.NextOf(block))
        {
            const std::uint32_t count = remaining < Pool.BlockSize() ? remaining : Pool.BlockSize();
            visit(Pool.First(block), count);
            remaining -= count;
        }
    }

    [[nodiscard]] const ParticleBlockPool& Blocks() const { return Pool; }
    [[nodiscard]] const ParticleLimits& Limits() const { return Bounds; }
    [[nodiscard]] const ParticleUpdateStats& LastUpdate() const { return Stats; }
    // Where the last Advance's particles leave marks, in the order they were stepped.
    [[nodiscard]] std::span<const ParticleContactMark> ContactMarks() const { return MarksToLeave; }
    void NoteUpdateMilliseconds(double milliseconds) { Stats.UpdateMilliseconds = milliseconds; }

    [[nodiscard]] std::uint32_t LiveParticles() const { return Live; }
    [[nodiscard]] std::size_t ActiveEffects() const { return Instances.Size(); }
    [[nodiscard]] std::size_t ActiveEmitters() const;
    [[nodiscard]] std::size_t PendingRequests() const { return Requests.size(); }
    [[nodiscard]] std::size_t ResidentEffects() const { return EffectsByAsset.size(); }

private:
    // A compiled effect some instance plays, leased while any does, held by
    // value so a reload replaces it only when Refresh says so.
    struct EffectSlot
    {
        DataAssetCacheHandle Lease;
        DataAssetHandle Asset;
        std::shared_ptr<const ParticleEffect> Effect;
        std::uint64_t Version = 0;
        std::uint32_t Users = 0;
        std::uint32_t Serial = 0;
        // Each emitter's contact effect and mark, resolved when the slot takes its definition.
        std::array<DataAssetHandle, kMaxParticleEmitters> ContactEffectAssets{};
        std::array<DataAssetHandle, kMaxParticleEmitters> ContactMarkAssets{};
    };

    // A relocation noted this frame, which Advance consumes.
    struct RelocationNote
    {
        ParticleEffectHandle Effect;
        std::uint32_t Serial = 0;
        Transform3f Mapping = Transform3f::Identity();
    };

    // An instance placed this frame after a relocation noted for it.
    struct RelocatedInstance
    {
        ParticleEffectHandle Effect;
        // Of its anchor, where that was last placed.
        ParticleEmitterFrame FrameBefore;
    };

    void Refresh(DataAssetCache& effects);
    [[nodiscard]] const RelocationNote* NoteFor(ParticleEffectHandle effect) const;
    // Its linked states, given an entry when it has none; the table holds one an instance at most.
    ParticleLinkedStates& LinkedEntryOf(ParticleEffectInstance& instance);
    // Whether any instance holds a table entry: with none, no instance has linked states or a passage.
    [[nodiscard]] bool HoldsLinkedStates() const { return LinkedTable.size() != FreeLinked.size(); }
    // Returns its entry once it holds no linked state.
    void ReleaseEmptyLinked(ParticleEffectInstance& instance);
    [[nodiscard]] const ParticlePathPassage* PassageOf(const ParticleEffectInstance& instance) const;
    // Sets every world-space state's FastestSquared from the particles it holds.
    void MeasureFastest();
    void MeasureFastest(ParticleEffectInstance& instance);
    // Turns each Relocated path into a path through the link its anchor passed, or a jump.
    void ResolveRelocations(std::span<const ResolvedLink> links);
    // Swaps each emitter's particles with its linked state's for an anchor that entered `link` at
    // `entered`, whose frame on that side was `nearSide`. False, and nothing changed, past
    // kMaxLinkedParticleStates.
    bool Rehome(ParticleEffectInstance& instance, LinkId link, DockSide entered,
                const ParticleEmitterFrame& nearSide);
    // Before a jump that turns its gravity: what its emitters hold stays behind in linked states of no link.
    // Returns how many emitters had no linked state free: what those hold falls the new way.
    [[nodiscard]] std::uint32_t LeaveBehindFallingAsBefore(ParticleEffectInstance& instance,
                                                           const ParticleEmitterFrame& before);
    // Marks the states whose particles may reach an aperture this update.
    void FindApertures(const ParticleEnvironment& environment, double seconds, double elapsed);
    [[nodiscard]] const Vec3d* RibbonHeadOf(const ParticleEffectInstance& instance, std::uint32_t emitter) const;
    // Decides whether each instance steps this update, and at what emission scale.
    void Attend(const ParticleEnvironment& environment);
    [[nodiscard]] bool MayBeSeen(const ParticleEffectInstance& instance, const ParticleViewer& viewer,
                                 const ParticleEnvironment& environment, bool linkedLive) const;
    void ResolveContactAssets(DataAssetCache& effects, EffectSlot& slot) const;
    void PlanCollisionRays(const ParticleEnvironment& environment);
    [[nodiscard]] std::uint32_t ContactEffectRoom() const;
    // What a colliding emitter's contacts may ask for of what this update has left, and then what they took of it.
    [[nodiscard]] ParticleStepContacts ContactsOf(const ParticleEffectInstance& instance, std::uint32_t emitter,
                                                  const ParticleEnvironment& environment);
    void TakeWhatContactsUsed(const ParticleStepContacts& contacts);
    // The rays a state holding `holding` particles when the rays were planned is
    // promised before any state stepped ahead of it may take them.
    [[nodiscard]] std::uint32_t RaysHeldFor(const ParticleEffectInstance& instance,
                                            const ParticleEmitterDefinition& definition,
                                            const ParticleEmitterState& state, bool home,
                                            std::uint32_t holding) const;
    // Every state of a stepping world-space instance whose emitter collides, in step order.
    template <typename Fn>
    void ForEachCollidingState(Fn&& visit) const
    {
        const bool linked = HoldsLinkedStates();
        Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
            if (instance.Space != ParticleSimulationSpace::World || instance.Activity == ParticleActivity::Paused)
                return;
            const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                if (effect.Emitters[emitter].Collision.Enabled)
                    visit(instance, effect.Emitters[emitter], instance.Emitters[emitter], true);
            if (linked) [[unlikely]]
                for (const ParticleLinkedState& state : LinkedStatesOf(instance))
                    if (effect.Emitters[state.Emitter].Collision.Enabled)
                        visit(instance, effect.Emitters[state.Emitter], state.State, false);
        });
    }
    // Its next step begins where the step ends: nothing spawns along a path to here.
    static void Jump(ParticleEffectInstance& instance);
    void Restart(ParticleEffectInstance& instance, const ParticleEffect& effect);
    [[nodiscard]] std::uint32_t BindEffect(DataAssetCache& effects, DataAssetHandle asset);
    void ReleaseEffect(std::uint32_t slot);
    // Moves the particles of every emitter that does not collide across
    // environment.Jobs, when there is wander enough, before the serial steps.
    void MoveAhead(double seconds, double elapsed, const ParticleEnvironment& environment);
    // Steps every stepping instance, by the form that tests for links only while one is active
    // or a linked state is held.
    void StepInstances(double seconds, double elapsed, const ParticleEnvironment& environment);
    template <bool kMayLink>
    void Step(ParticleEffectInstance& instance, double seconds, double elapsed, const ParticleEnvironment& environment);
    void FreeParticles(ParticleEffectInstance& instance);
    [[nodiscard]] bool Retires(const ParticleEffectInstance& instance, bool linkedLive) const;
    void EndNow(ParticleEffectHandle handle, ParticleEffectInstance& instance, ParticleEndPolicy policy);

    ParticleLimits Bounds;
    ParticleBlockPool Pool;
    HandlePool<ParticleEffectInstanceTag, ParticleEffectInstance> Instances;
    std::vector<EffectSlot> Effects;
    std::vector<std::uint32_t> FreeEffectSlots;
    std::unordered_map<std::uint64_t, std::uint32_t> EffectsByAsset;
    std::unordered_map<EntityId, ParticleEffectHandle, EntityIdHash> Placed;
    std::vector<ParticleSpawnRequest> Requests;
    // Kept until the request of that holder starts or is withdrawn. A request that nobody holds is never withdrawn.
    struct RequestedEffect
    {
        LeaseOwner Holder;
        AssetLease Effect;
    };
    std::vector<RequestedEffect> RequestedEffects;
    std::vector<ParticleContactMark> MarksToLeave;
    std::vector<ParticleEffectHandle> StartedThisFrame;
    std::vector<ParticleEffectHandle> Retiring;
    // At most one entry an instance.
    std::vector<RelocatedInstance> Relocating;
    // At most one an instance; cleared when Advance has consumed them.
    std::vector<RelocationNote> RelocationNotes;
    // Reserved to Limits().Effects when first used, so an entry never moves.
    std::vector<ParticleLinkedStates> LinkedTable;
    std::vector<std::uint32_t> FreeLinked;
    // The last Advance stepped with links active, so every world-space state's FastestSquared holds.
    bool FastestKnown = false;
    struct NearbyAperture
    {
        const ApertureFrame* Frame;
        Aabb3d Bounds;
    };
    // FindApertures' scratch: the apertures a particle may enter, valid within one call.
    std::vector<NearbyAperture> Apertures;
    std::uint32_t RefusedRequestsSinceUpdate = 0;
    std::uint32_t NextEffectSerial = 1;
    std::uint64_t UnseededState = 0;
    // Counts frames from one, so an instance never placed reads as hidden.
    std::uint64_t FrameSerial = 0;
    std::uint32_t Live = 0;
    // This update's collision rays: what is left, the shares held for emitters
    // not yet stepped, and the share each colliding emitter is promised.
    std::uint32_t RaysLeft = 0;
    std::uint32_t RaysHeld = 0;
    std::uint32_t RayShare = 0;
    std::uint32_t ContactEffectsLeft = 0;
    std::uint32_t ContactMarksLeft = 0;
    ParticleUpdateStats Stats;

    // An emitter MoveAhead moved this update, which its step then does not move.
    struct MovedEmitter
    {
        const ParticleEmitterState* State = nullptr;
        ParticleMovedBounds Bounds;
    };
    // Particles [Block's first, + Count) of a moved emitter, one job's share.
    struct MoveRange
    {
        ParticleEffectInstance* Instance = nullptr;
        ParticleEmitterState* State = nullptr;
        const ::GravityFrame* GravityFrame = nullptr;
        std::uint32_t Emitter = 0;
        std::uint32_t Block = 0;
        std::uint32_t Count = 0;
        std::uint32_t Moved = 0;
        ParticleMovedBounds Bounds;
    };
    std::vector<MovedEmitter> Moved;
    std::vector<MoveRange> MoveRanges;
    std::size_t NextMoved = 0;
};
