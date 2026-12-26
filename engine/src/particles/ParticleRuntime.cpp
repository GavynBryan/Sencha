#include <particles/ParticleRuntime.h>

#include "ParticleStateStep.h"

#include <assets/data/DataAssetCache.h>
#include <core/hash/SplitMix64.h>
#include <ecs/World.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleSampling.h>
#include <jobs/JobSystem.h>
#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/RigidMapping.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <ranges>

namespace
{
constexpr std::uint32_t kNoEffectSlot = 0xFFFFFFFFu;
// How near where the anchor is drawn its path carried through a link must land.
constexpr float kAnchorLandingMetres = 1.0e-2f;

ParticleLimits Normalized(ParticleLimits limits)
{
    limits.BlockSize = std::max<std::uint32_t>(limits.BlockSize, 1);
    limits.Particles = std::max(limits.Particles, limits.BlockSize);
    limits.Effects = std::max<std::uint32_t>(limits.Effects, 1);
    return limits;
}

// An anchor that has moved less than this since its last step stands still.
constexpr float kStillAnchorMetres = 1.0e-3f;

// What an instance does while it cannot be seen: its effect's choice, or its
// kind's. A placed one pauses by default only while its anchor stands still,
// since a paused moving anchor would leave a gap along the path it travelled.
ParticleUnseenPolicy UnseenPolicyOf(ParticleInstanceKind kind, ParticleUnseenPolicy authored, bool moving)
{
    if (authored != ParticleUnseenPolicy::ByKind)
        return authored;
    return kind == ParticleInstanceKind::Placed && !moving ? ParticleUnseenPolicy::Pause
                                                           : ParticleUnseenPolicy::Simulate;
}

Aabb3d BoxAround(const Vec3d& a, const Vec3d& b)
{
    return Aabb3d(Vec3d(std::min(a.X, b.X), std::min(a.Y, b.Y), std::min(a.Z, b.Z)),
                  Vec3d(std::max(a.X, b.X), std::max(a.Y, b.Y), std::max(a.Z, b.Z)));
}

bool EmissionDone(const ParticleEmitterDefinition& definition, const ParticleEmitterState& state,
                  const ParticleEffectInstance& instance)
{
    if (instance.Emission == ParticleEmission::Stopped)
        return true;
    // Nothing would ever stop an endless emitter once its instance follows nothing.
    if (definition.Endless)
        return instance.Kind == ParticleInstanceKind::Transient;
    // Before its first step an emitter's clock reads zero, so a burst at zero is
    // due but has not fired.
    return state.Age >= definition.EmissionEnd && state.NextBurst >= definition.Bursts.size();
}

void SwapChains(ParticleEmitterState& a, ParticleEmitterState& b)
{
    std::swap(a.Count, b.Count);
    std::swap(a.Head, b.Head);
    std::swap(a.Tail, b.Tail);
    std::swap(a.Bounds, b.Bounds);
    std::swap(a.FastestSquared, b.FastestSquared);
    std::swap(a.StripBroken, b.StripBroken);
}


// Whether a queued request or a playing instance is what `asked` would start, whatever its effect.
template <typename Started>
bool StartsAlike(const Started& started, const ParticleSpawnRequest& asked)
{
    // A seed of zero picks one at the start, so it matches whichever was picked.
    return (asked.Seed == 0 || started.Seed == asked.Seed) && started.Color == asked.Color
        && started.Space == asked.Space && started.OnRelease == asked.OnRelease && started.OnLost == asked.OnLost
        && started.Anchor == asked.Anchor;
}
} // namespace

ParticleRuntime::ParticleRuntime(const ParticleLimits& limits)
    : Bounds(Normalized(limits))
    , Pool(Bounds.BlockSize, (Bounds.Particles + Bounds.BlockSize - 1) / Bounds.BlockSize)
{
    Requests.reserve(Bounds.SpawnRequests);
    RequestedEffects.reserve(Bounds.SpawnRequests);
    Effects.reserve(Bounds.Effects);
    FreeEffectSlots.reserve(Bounds.Effects);
    StartedThisFrame.reserve(Bounds.SpawnRequests);
    Retiring.reserve(Bounds.Effects);
    Placed.reserve(Bounds.Effects);
    Relocating.reserve(Bounds.Effects);
    RelocationNotes.reserve(Bounds.Effects);
}

ParticleRuntime::~ParticleRuntime() = default;

bool ParticleRuntime::Enqueue(const ParticleSpawnRequest& request, AssetLease effect)
{
    if (Requests.size() >= Bounds.SpawnRequests)
    {
        ++RefusedRequestsSinceUpdate;
        return false;
    }
    Requests.push_back(request);
    if (effect.IsValid())
        RequestedEffects.push_back({ request.Holder, std::move(effect) });
    return true;
}

void ParticleRuntime::Update(DataAssetCache& effects, double seconds, const ParticleEnvironment& environment)
{
    Admit(effects);
    Advance(effects, seconds, environment);
}

void ParticleRuntime::Admit(DataAssetCache& effects)
{
    Stats = {};
    Stats.RefusedRequests = RefusedRequestsSinceUpdate;
    RefusedRequestsSinceUpdate = 0;
    StartedThisFrame.clear();
    ++FrameSerial;
    for (const ParticleSpawnRequest& request : Requests)
        (void)Start(effects, request);
    Requests.clear();
    RequestedEffects.clear();
}

void ParticleRuntime::Advance(DataAssetCache& effects, double seconds, const ParticleEnvironment& environment)
{
    const double elapsed = std::isfinite(seconds) ? std::max(seconds, 0.0) : 0.0;
    const double step = std::min(elapsed, static_cast<double>(Settings.MaxStepSeconds));
    Stats.SteppedSeconds = static_cast<float>(step);
    Stats.DroppedSeconds = static_cast<float>(elapsed - step);

    Refresh(effects);
    Attend(environment);
    ResolveRelocations(environment.Links);
    FindApertures(environment, step, elapsed);
    PlanCollisionRays(environment);
    ContactEffectsLeft = ContactEffectRoom();
    ContactMarksLeft = Settings.MaxContactMarks;
    MarksToLeave.clear();
    MoveAhead(step, elapsed, environment);
    StepInstances(step, elapsed, environment);

    Retiring.clear();
    const bool linkedLive = HoldsLinkedStates();
    Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
        if (Retires(instance, linkedLive))
            Retiring.push_back(handle);
    });
    for (const ParticleEffectHandle handle : Retiring)
        if (Destroy(handle))
            ++Stats.EffectsRetired;
    if (!RelocationNotes.empty())
        std::erase_if(RelocationNotes, [&](const RelocationNote& note) {
            const ParticleEffectInstance* instance = Instances.Find(note.Effect);
            return instance == nullptr || instance->AnchorSerial == note.Serial;
        });
    FastestKnown = !environment.Links.empty();
}

ParticleEffectHandle ParticleRuntime::Start(DataAssetCache& effects, const ParticleSpawnRequest& request)
{
    if (Instances.Size() >= Bounds.Effects)
    {
        ++Stats.RefusedEffects;
        return {};
    }
    const std::uint32_t slot = BindEffect(effects, request.Effect);
    if (slot == kNoEffectSlot)
    {
        ++Stats.UnresolvedEffects;
        return {};
    }
    if (request.Space == ParticleSimulationSpace::Local && Effects[slot].Effect->Collides)
    {
        ++Stats.RefusedLocalCollision;
        // Bound for this request alone, the slot goes with it.
        ++Effects[slot].Users;
        ReleaseEffect(slot);
        return {};
    }
    ParticleEffectInstance instance;
    instance.EffectSlot = slot;
    instance.Seed = request.Seed != 0 ? request.Seed : SplitMix64(UnseededState);
    instance.Scale = request.Scale;
    instance.Color = request.Color;
    instance.Kind = request.Kind;
    instance.Space = request.Space;
    instance.OnRelease = request.OnRelease;
    instance.OnLost = request.OnLost;
    instance.Depth = request.Depth;
    instance.Holder = request.Holder;
    instance.Anchor = request.Anchor;
    instance.Frame.Origin = request.Point;
    instance.Frame.GravityFrame = request.GravityFrame;
    instance.Frame.Axis =
        request.Normal.SqrMagnitude() > 1.0e-12f ? request.Normal.Normalized() : UpOf(request.GravityFrame);
    instance.StepFrom = request.Point;
    instance.EmitterCount =
        static_cast<std::uint32_t>(std::min(Effects[slot].Effect->Emitters.size(), kMaxParticleEmitters));
    const ParticleEffectHandle handle = Instances.Emplace(std::move(instance));
    ++Effects[slot].Users;
    if (request.Kind == ParticleInstanceKind::Placed)
        Placed.insert_or_assign(request.Anchor.Entity, handle);
    StartedThisFrame.push_back(handle);
    ++Stats.EffectsStarted;
    return handle;
}

void ParticleRuntime::Place(ParticleEffectHandle effect, const ParticleEmitterFrame& frame, std::uint32_t serial)
{
    ParticleEffectInstance* instance = Instances.Find(effect);
    if (instance == nullptr || instance->Kind == ParticleInstanceKind::Transient)
        return;
    // A fresh instance paused before its first step keeps where it was first
    // placed, so the frame it starts moving it steps from there.
    const bool placedBefore =
        instance->PlacedIn != 0 && (instance->PlacedIn + 1 == FrameSerial || instance->PlacedIn == FrameSerial);
    const bool jumped = !placedBefore || serial != instance->AnchorSerial;
    // One relocation noted for the serial it is now drawn after: a path through a link, not a jump.
    const auto noted = [&] {
        const RelocationNote* note = NoteFor(effect);
        return note != nullptr && note->Serial == serial;
    };
    const bool relocated = placedBefore && serial == instance->AnchorSerial + 1
                        && instance->Space == ParticleSimulationSpace::World && !RelocationNotes.empty() && noted();
    const ParticleEmitterFrame frameBefore = instance->Frame;
    instance->Frame = frame;
    // ParticleStepReach adds one pull to FastestSquared. After a turn that is the new pull, so the speeds
    // the old one gave must be in FastestSquared already.
    if (!SameFrameBytes(frameBefore.GravityFrame, frame.GravityFrame))
        MeasureFastest(*instance);
    if (relocated && instance->Path != ParticleStepPath::Relocated)
    {
        instance->Path = ParticleStepPath::Relocated;
        Relocating.push_back({ .Effect = effect, .FrameBefore = frameBefore });
    }
    else if (jumped)
    {
        Stats.RefusedCrossings += LeaveBehindFallingAsBefore(*instance, frameBefore);
        Jump(*instance);
    }
    instance->AnchorSerial = serial;
    instance->PlacedIn = FrameSerial;
}

void ParticleRuntime::NoteRelocation(ParticleEffectHandle effect, std::uint32_t serial, const Transform3f& mapping)
{
    if (!Instances.Contains(effect))
        return;
    if (const auto found = std::ranges::find(RelocationNotes, effect, &RelocationNote::Effect);
        found != RelocationNotes.end())
        *found = { .Effect = effect, .Serial = serial, .Mapping = mapping };
    else
        RelocationNotes.push_back({ .Effect = effect, .Serial = serial, .Mapping = mapping });
}

void ParticleRuntime::Jump(ParticleEffectInstance& instance)
{
    instance.StepFrom = instance.Frame.Origin;
    instance.Path = ParticleStepPath::Straight;
    // Local-space particles jump with their frame, so only a world-space ribbon breaks.
    if (instance.Space == ParticleSimulationSpace::World)
        for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
            instance.Emitters[emitter].StripBroken = true;
}

const Vec3d* ParticleRuntime::RibbonHeadOf(const ParticleEffectInstance& instance, std::uint32_t emitter) const
{
    const ParticleEmitterDefinition& definition = Effects[instance.EffectSlot].Effect->Emitters[emitter];
    const bool emits = instance.Emission == ParticleEmission::Playing && IsPresented(instance)
                    && !EmissionDone(definition, instance.Emitters[emitter], instance);
    return definition.Render == ParticleRenderMode::Ribbon && emits ? &instance.Frame.Origin : nullptr;
}

void ParticleRuntime::SetSuspended(ParticleEffectHandle effect, bool suspended)
{
    ParticleEffectInstance* instance = Instances.Find(effect);
    if (instance == nullptr || instance->Emission == ParticleEmission::Stopped)
        return;
    instance->Emission = suspended ? ParticleEmission::Suspended : ParticleEmission::Playing;
}

void ParticleRuntime::SetColor(ParticleEffectHandle effect, const Vec3d& color)
{
    if (ParticleEffectInstance* instance = Instances.Find(effect))
        instance->Color = color;
}

void ParticleRuntime::End(ParticleEffectHandle effect, ParticleEndPolicy policy)
{
    if (ParticleEffectInstance* instance = Instances.Find(effect))
        EndNow(effect, *instance, policy);
}

void ParticleRuntime::EndNow(ParticleEffectHandle handle, ParticleEffectInstance& instance, ParticleEndPolicy policy)
{
    ++Stats.EffectsEnded;
    if (policy == ParticleEndPolicy::Destroy)
    {
        (void)Destroy(handle);
        return;
    }
    if (instance.Kind == ParticleInstanceKind::Placed)
        Placed.erase(instance.Anchor.Entity);
    instance.Kind = ParticleInstanceKind::Transient;
    instance.Holder = {};
    instance.Anchor = {};
    instance.StepFrom = instance.Frame.Origin;
    instance.Path = ParticleStepPath::Straight;
    instance.Emission = policy == ParticleEndPolicy::Expire ? ParticleEmission::Stopped : ParticleEmission::Playing;
}

ParticleEndPolicy ParticleRuntime::LossPolicyOf(const ParticleEffectInstance& instance) const
{
    // Local-space particles were hidden with their anchor, so an anchor lost while hidden takes them
    // with it rather than showing them again where it was.
    const bool hidden = !WasPresented(instance);
    return instance.Space == ParticleSimulationSpace::Local && hidden ? ParticleEndPolicy::Destroy : instance.OnLost;
}

std::size_t ParticleRuntime::Release(const LeaseOwner& holder, const World& world)
{
    // Transient requests, vfx.emit's and contact effects', hold no lease: none is theirs to let go.
    if (!holder.IsSet())
        return 0;
    const std::size_t queued = Requests.size();
    std::erase_if(Requests, [&](const ParticleSpawnRequest& request) { return request.Holder == holder; });
    std::erase_if(RequestedEffects, [&](const RequestedEffect& effect) { return effect.Holder == holder; });
    std::size_t released = queued - Requests.size();
    Retiring.clear();
    Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
        if (instance.Kind == ParticleInstanceKind::Held && instance.Holder == holder)
            Retiring.push_back(handle);
    });
    for (const ParticleEffectHandle handle : Retiring)
        if (ParticleEffectInstance* instance = Instances.Find(handle))
        {
            const bool lost = !world.IsAlive(instance->Anchor.Entity);
            EndNow(handle, *instance, lost ? LossPolicyOf(*instance) : instance->OnRelease);
            ++released;
        }
    Retiring.clear();
    return released;
}

bool ParticleRuntime::Holds(const LeaseOwner& holder, const ParticleSpawnRequest& request) const
{
    for (const ParticleSpawnRequest& queued : Requests)
        if (queued.Holder == holder && queued.Effect == request.Effect && StartsAlike(queued, request))
            return true;
    bool held = false;
    Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
        held = held
            || (instance.Kind == ParticleInstanceKind::Held && instance.Holder == holder
                && Effects[instance.EffectSlot].Asset == request.Effect && StartsAlike(instance, request));
    });
    return held;
}

ParticleEffectHandle ParticleRuntime::PlacedBy(EntityId entity) const
{
    const auto found = Placed.find(entity);
    return found != Placed.end() ? found->second : ParticleEffectHandle{};
}

bool ParticleRuntime::Destroy(ParticleEffectHandle effect)
{
    ParticleEffectInstance* instance = Instances.Find(effect);
    if (instance == nullptr)
        return false;
    if (instance->Kind == ParticleInstanceKind::Placed)
        Placed.erase(instance->Anchor.Entity);
    FreeParticles(*instance);
    ReleaseEffect(instance->EffectSlot);
    return Instances.Erase(effect);
}

void ParticleRuntime::Clear()
{
    Retiring.clear();
    Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance&) { Retiring.push_back(handle); });
    for (const ParticleEffectHandle handle : Retiring)
        (void)Destroy(handle);
    Retiring.clear();
    Requests.clear();
    RequestedEffects.clear();
    MarksToLeave.clear();
}

std::size_t ParticleRuntime::ActiveEmitters() const
{
    std::size_t active = 0;
    Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
        active += instance.EmitterCount + LinkedStatesOf(instance).size();
    });
    return active;
}

void ParticleRuntime::Refresh(DataAssetCache& effects)
{
    for (std::uint32_t index = 0; index < Effects.size(); ++index)
    {
        EffectSlot& slot = Effects[index];
        if (slot.Users == 0)
            continue;
        const std::uint64_t version = effects.GetReloadVersion(slot.Asset);
        if (version == slot.Version)
            continue;
        slot.Version = version;
        std::shared_ptr<const ParticleEffect> reloaded =
            effects.TryGetShared<ParticleEffect>(slot.Asset, kParticleEffectType);
        const bool restart = reloaded != nullptr && !reloaded->Emitters.empty();
        if (restart)
        {
            slot.Effect = std::move(reloaded);
            slot.Serial = NextEffectSerial++;
            ResolveContactAssets(effects, slot);
        }
        Retiring.clear();
        Instances.ForEach([&](ParticleEffectHandle handle, ParticleEffectInstance& instance) {
            if (instance.EffectSlot != index)
                return;
            if (!restart)
            {
                Retiring.push_back(handle);
                return;
            }
            Restart(instance, *slot.Effect);
            ++Stats.EffectsRestarted;
        });
        for (const ParticleEffectHandle handle : Retiring)
            if (Destroy(handle))
                ++Stats.EffectsRetired;
    }
}

void ParticleRuntime::Attend(const ParticleEnvironment& environment)
{
    const std::span<const ParticleViewer> viewers = environment.Viewers;
    const bool linkedLive = HoldsLinkedStates();
    Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
        instance.EmissionScale = 1.0f;
        const ParticleDetail& detail = Effects[instance.EffectSlot].Effect->Detail;
        ParticleActivity activity = ParticleActivity::Stepping;
        // A transient instance must run to its end, and a hidden anchored one
        // emits nothing and must age its particles out so it can retire.
        if (!viewers.empty() && instance.Kind != ParticleInstanceKind::Transient && IsPresented(instance))
        {
            const float far = detail.FarDistance * Settings.FarDistanceScale;
            const auto beyondFar = [&](const ParticleViewer& viewer) {
                return (viewer.Position - instance.Frame.Origin).SqrMagnitude() > far * far;
            };
            if (far > 0.0f && std::ranges::all_of(viewers, beyondFar))
            {
                instance.EmissionScale = detail.FarRate;
                ++Stats.EffectsFar;
            }
            const bool moving = (instance.Frame.Origin - instance.StepFrom).SqrMagnitude()
                              > kStillAnchorMetres * kStillAnchorMetres;
            if (Settings.PauseUnseen
                && UnseenPolicyOf(instance.Kind, detail.WhenUnseen, moving) == ParticleUnseenPolicy::Pause
                && std::ranges::none_of(viewers, [&](const ParticleViewer& viewer) {
                       return MayBeSeen(instance, viewer, environment, linkedLive);
                   }))
                activity = ParticleActivity::Paused;
        }
        // Only a pause that holds while its anchor moves can have let it travel
        // unstepped; the placed default pauses a still anchor, whose path from
        // where it stood is the path it took.
        const bool pausedWhileMoving =
            UnseenPolicyOf(instance.Kind, detail.WhenUnseen, /*moving*/ true) == ParticleUnseenPolicy::Pause;
        if (activity == ParticleActivity::Paused)
            ++Stats.EffectsPaused;
        else if (instance.Activity == ParticleActivity::Paused && pausedWhileMoving)
            // It resumes as across a jump: nothing spawns along the path it travelled unseen.
            Jump(instance);
        instance.Activity = activity;
    });
}

// Whether anything the instance holds or could spawn may yet reach the view: a
// particle stays within its travel bound of where it is and of where it spawns.
bool ParticleRuntime::MayBeSeen(const ParticleEffectInstance& instance, const ParticleViewer& viewer,
                                const ParticleEnvironment& environment, bool linkedLive) const
{
    const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
    const bool local = instance.Space == ParticleSimulationSpace::Local;
    const bool jumps = local || instance.Fresh || instance.Activity == ParticleActivity::Paused;
    const Gravity own = GravityIn(environment.Gravity, instance.Frame.GravityFrame);
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
        const ParticleEmitterState& state = instance.Emitters[emitter];
        const float travel = ParticleTravelBound(definition, own, environment.Wind);
        const Aabb3d drawn = ParticleDrawnBounds(definition, state, local ? &instance.Frame : nullptr);
        if (drawn.IsValid() && viewer.View.IntersectsAabb(GrownBy(drawn, travel)))
            return true;
        if (instance.Emission != ParticleEmission::Playing || EmissionDone(definition, state, instance))
            continue;
        // A moving emitter's velocity reaches its particles: there is no bound on where they go.
        if (!local && definition.InheritVelocity > 0.0f)
            return true;
        Aabb3d spawns = Aabb3d::Empty();
        spawns.ExpandToInclude(instance.Frame.Origin);
        spawns.ExpandToInclude(jumps ? instance.Frame.Origin : instance.StepFrom);
        if (viewer.View.IntersectsAabb(GrownBy(spawns, travel + definition.MaxReach)))
            return true;
    }
    if (!linkedLive)
        return false;
    for (const ParticleLinkedState& state : LinkedStatesOf(instance))
    {
        const ParticleEmitterDefinition& definition = effect.Emitters[state.Emitter];
        const Aabb3d drawn = ParticleDrawnBounds(definition, state.State, nullptr);
        const float travel =
            ParticleTravelBound(definition, GravityIn(environment.Gravity, state.GravityFrame), environment.Wind);
        if (drawn.IsValid() && viewer.View.IntersectsAabb(GrownBy(drawn, travel)))
            return true;
    }
    return false;
}

void ParticleRuntime::Restart(ParticleEffectInstance& instance, const ParticleEffect& effect)
{
    FreeParticles(instance);
    instance.EmitterCount = static_cast<std::uint32_t>(std::min(effect.Emitters.size(), kMaxParticleEmitters));
    instance.Emitters.fill(ParticleEmitterState{});
}

std::uint32_t ParticleRuntime::BindEffect(DataAssetCache& effects, DataAssetHandle asset)
{
    if (const auto found = EffectsByAsset.find(asset.ToToken()); found != EffectsByAsset.end())
        return found->second;
    std::shared_ptr<const ParticleEffect> effect = effects.TryGetShared<ParticleEffect>(asset, kParticleEffectType);
    if (effect == nullptr || effect->Emitters.empty())
        return kNoEffectSlot;
    std::uint32_t index = 0;
    if (!FreeEffectSlots.empty())
    {
        index = FreeEffectSlots.back();
        FreeEffectSlots.pop_back();
    }
    else
    {
        index = static_cast<std::uint32_t>(Effects.size());
        Effects.emplace_back();
    }
    EffectSlot& slot = Effects[index];
    slot.Lease = DataAssetCacheHandle(&effects, asset);
    slot.Asset = asset;
    slot.Effect = std::move(effect);
    slot.Version = effects.GetReloadVersion(asset);
    slot.Users = 0;
    slot.Serial = NextEffectSerial++;
    ResolveContactAssets(effects, slot);
    EffectsByAsset.emplace(asset.ToToken(), index);
    return index;
}

void ParticleRuntime::ResolveContactAssets(DataAssetCache& effects, EffectSlot& slot) const
{
    slot.ContactEffectAssets.fill({});
    slot.ContactMarkAssets.fill({});
    const std::size_t emitters = std::min(slot.Effect->Emitters.size(), kMaxParticleEmitters);
    for (std::size_t emitter = 0; emitter < emitters; ++emitter)
    {
        const ParticleCollisionDefinition& collision = slot.Effect->Emitters[emitter].Collision;
        slot.ContactMarkAssets[emitter] = effects.Find(collision.ContactMark);
        const DataAssetHandle handle = effects.Find(collision.ContactEffect);
        const ParticleEffect* played = effects.TryGet<ParticleEffect>(handle, kParticleEffectType);
        // A contact effect ends by itself, as anything vfx.emit plays must.
        if (played != nullptr && !played->Endless)
            slot.ContactEffectAssets[emitter] = handle;
    }
}

void ParticleRuntime::PlanCollisionRays(const ParticleEnvironment& environment)
{
    RaysLeft = Settings.MaxCollisionRays;
    RaysHeld = 0;
    RayShare = 0;
    if (environment.Collision == nullptr)
        return;
    std::uint32_t colliding = 0;
    ForEachCollidingState([&](const ParticleEffectInstance&, const ParticleEmitterDefinition&,
                              const ParticleEmitterState&, bool) { ++colliding; });
    if (colliding == 0)
        return;
    RayShare = RaysLeft / colliding;
    ForEachCollidingState([&](const ParticleEffectInstance& instance, const ParticleEmitterDefinition& definition,
                              const ParticleEmitterState& state, bool home) {
        RaysHeld += RaysHeldFor(instance, definition, state, home, state.Count);
    });
}

std::uint32_t ParticleRuntime::ContactEffectRoom() const
{
    // Contact effects are optional: they leave the last quarter of the instances
    // and of the particle blocks to what content starts.
    const std::size_t reserved = Bounds.Effects / 4;
    const std::size_t used = Instances.Size() + Requests.size();
    if (Pool.FreeBlocks() < Pool.BlockCount() / 4 || used + reserved >= Bounds.Effects)
        return 0;
    return static_cast<std::uint32_t>(std::min<std::size_t>(
        { Settings.MaxContactEffects, Bounds.Effects - reserved - used, Bounds.SpawnRequests - Requests.size() }));
}

std::uint32_t ParticleRuntime::RaysHeldFor(const ParticleEffectInstance& instance,
                                           const ParticleEmitterDefinition& definition,
                                           const ParticleEmitterState& state, bool home,
                                           std::uint32_t holding) const
{
    // At most what it could need: every particle it may hold while it still emits,
    // the ones it holds once it has finished. A linked state never emits.
    const bool emitting = home && instance.Emission == ParticleEmission::Playing && IsPresented(instance)
                       && !EmissionDone(definition, state, instance);
    std::uint32_t held = std::min(RayShare, emitting ? definition.MaxParticles : holding);
    if (definition.Collision.MaxRays > 0)
        held = std::min(held, definition.Collision.MaxRays);
    return held;
}

void ParticleRuntime::ReleaseEffect(std::uint32_t slot)
{
    EffectSlot& effect = Effects[slot];
    if (--effect.Users > 0)
        return;
    EffectsByAsset.erase(effect.Asset.ToToken());
    effect.Lease.Reset();
    effect.Effect.reset();
    effect.Asset = {};
    FreeEffectSlots.push_back(slot);
}

void ParticleRuntime::MoveAhead(double seconds, double elapsed, const ParticleEnvironment& environment)
{
    Moved.clear();
    MoveRanges.clear();
    NextMoved = 0;
    JobSystem* jobs = environment.Jobs;
    if (jobs == nullptr)
        return;
    // Every state that moves without colliding or meeting an aperture, a visit
    // each, in the order the steps take them: a crossing moves particles between chains.
    const bool links = !environment.Links.empty();
    const bool linkedLive = HoldsLinkedStates();
    const auto forEachMover = [&](auto&& visit) {
        Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
            if (instance.Activity != ParticleActivity::Stepping)
                return;
            const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
            const auto consider = [&](std::uint32_t emitter, ParticleEmitterState& state,
                                      const GravityFrame& gravityFrame) {
                const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
                if (state.Count > 0 && !ParticleStateCollides(instance, definition, environment) && !(links && state.MeetsAperture))
                    visit(instance, definition, emitter, state, gravityFrame);
            };
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                consider(emitter, instance.Emitters[emitter], instance.Frame.GravityFrame);
            if (linkedLive && instance.Linked != kNoLinkedStates) [[unlikely]]
                for (ParticleLinkedState& state : LinkedTable[instance.Linked].States
                                                      | std::views::take(LinkedTable[instance.Linked].Count))
                    consider(state.Emitter, state.State, state.GravityFrame);
        });
    };
    std::uint32_t wanderers = 0;
    forEachMover([&](const ParticleEffectInstance&, const ParticleEmitterDefinition& definition, std::uint32_t,
                     const ParticleEmitterState& state, const GravityFrame&) {
        if (definition.Turbulence > 0.0f)
            wanderers += state.Count;
    });
    if (wanderers < kParallelWanderers)
        return;
    const std::uint32_t blocksPerJob = std::max<std::uint32_t>(kParticlesPerMoveJob / Pool.BlockSize(), 1);
    forEachMover([&](ParticleEffectInstance& instance, const ParticleEmitterDefinition&, std::uint32_t emitter,
                     ParticleEmitterState& state, const GravityFrame& gravityFrame) {
        const auto moved = static_cast<std::uint32_t>(Moved.size());
        Moved.push_back({ .State = &state, .Bounds = {} });
        std::uint32_t block = state.Head;
        for (std::uint32_t remaining = state.Count; remaining > 0;)
        {
            const std::uint32_t count = std::min(remaining, blocksPerJob * Pool.BlockSize());
            MoveRanges.push_back({ .Instance = &instance,
                                   .State = &state,
                                   .GravityFrame = &gravityFrame,
                                   .Emitter = emitter,
                                   .Block = block,
                                   .Count = count,
                                   .Moved = moved,
                                   .Bounds = {} });
            remaining -= count;
            for (std::uint32_t skipped = 0; skipped < blocksPerJob && remaining > 0; ++skipped)
                block = Pool.NextOf(block);
        }
    });
    jobs->ParallelFor(static_cast<std::uint32_t>(MoveRanges.size()), [&](std::uint32_t index) {
        MoveRange& range = MoveRanges[index];
        ParticleEffectInstance& instance = *range.Instance;
        // Moving touches only the range's particles: no counts, no contacts, no pool links.
        ParticleUpdateStats untouchedStats;
        std::uint32_t untouchedLive = 0;
        ParticleStepContacts none;
        const ParticleStepMotion motion = ParticleStepMotionOf<false>(instance, elapsed, environment);
        range.Bounds = MoveParticleState({ .Pool = Pool,
                                           .Stats = untouchedStats,
                                           .Live = untouchedLive,
                                           .Definition = Effects[instance.EffectSlot].Effect->Emitters[range.Emitter],
                                           .State = *range.State,
                                           .GravityFrame = *range.GravityFrame,
                                           .EffectSeed = instance.Seed,
                                           .Scale = instance.Scale,
                                           .Emitter = range.Emitter,
                                           .Motion = motion,
                                           .Contacts = none },
                                         links && instance.Space == ParticleSimulationSpace::World,
                                         static_cast<float>(instance.Fresh ? 0.0 : seconds), range.Block, range.Count);
    });
    for (const MoveRange& range : MoveRanges)
    {
        ParticleMovedBounds& bounds = Moved[range.Moved].Bounds;
        bounds.Lowest = Vec3d(std::min(bounds.Lowest.X, range.Bounds.Lowest.X), std::min(bounds.Lowest.Y, range.Bounds.Lowest.Y),
                              std::min(bounds.Lowest.Z, range.Bounds.Lowest.Z));
        bounds.Highest = Vec3d(std::max(bounds.Highest.X, range.Bounds.Highest.X),
                               std::max(bounds.Highest.Y, range.Bounds.Highest.Y),
                               std::max(bounds.Highest.Z, range.Bounds.Highest.Z));
    }
}

const ParticleRuntime::RelocationNote* ParticleRuntime::NoteFor(ParticleEffectHandle effect) const
{
    const auto found = std::ranges::find(RelocationNotes, effect, &RelocationNote::Effect);
    return found != RelocationNotes.end() ? &*found : nullptr;
}

ParticleLinkedStates& ParticleRuntime::LinkedEntryOf(ParticleEffectInstance& instance)
{
    return AcquireLinkedStates(LinkedTable, FreeLinked, Bounds.Effects, instance);
}

void ParticleRuntime::ReleaseEmptyLinked(ParticleEffectInstance& instance)
{
    // A linked state retires with its last particle; the rest keep their order.
    ParticleLinkedStates& linked = LinkedTable[instance.Linked];
    std::uint32_t kept = 0;
    for (std::uint32_t index = 0; index < linked.Count; ++index)
        if (linked.States[index].State.Count > 0)
            linked.States[kept++] = linked.States[index];
    linked.Count = kept;
    if (kept > 0 || instance.Path == ParticleStepPath::ThroughLink)
        return;
    FreeLinked.push_back(instance.Linked);
    instance.Linked = kNoLinkedStates;
}

const ParticlePathPassage* ParticleRuntime::PassageOf(const ParticleEffectInstance& instance) const
{
    return instance.Path == ParticleStepPath::ThroughLink ? &LinkedTable[instance.Linked].Passage : nullptr;
}

void ParticleRuntime::MeasureFastest(ParticleEffectInstance& instance)
{
    if (instance.Space != ParticleSimulationSpace::World)
        return;
    const auto measure = [&](ParticleEmitterState& state) {
        float fastest = 0.0f;
        ForEachRun(state, [&](std::size_t first, std::uint32_t count) {
            const ParticleColumns columns = Pool.Columns();
            for (std::size_t p = first; p < first + count; ++p)
                fastest = std::max(fastest, Vec3d(columns.VelocityX[p], columns.VelocityY[p], columns.VelocityZ[p])
                                                .SqrMagnitude());
        });
        state.FastestSquared = fastest;
    };
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        measure(instance.Emitters[emitter]);
    if (instance.Linked != kNoLinkedStates)
        for (ParticleLinkedState& state :
             LinkedTable[instance.Linked].States | std::views::take(LinkedTable[instance.Linked].Count))
            measure(state.State);
}

void ParticleRuntime::MeasureFastest()
{
    Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) { MeasureFastest(instance); });
}

void ParticleRuntime::ResolveRelocations(std::span<const ResolvedLink> links)
{
    for (const RelocatedInstance& relocated : Relocating)
    {
        ParticleEffectInstance* found = Instances.Find(relocated.Effect);
        if (found == nullptr || found->Path != ParticleStepPath::Relocated)
            continue;
        ParticleEffectInstance& instance = *found;
        instance.Path = ParticleStepPath::Straight;
        const auto jump = [&] {
            Stats.RefusedCrossings += LeaveBehindFallingAsBefore(instance, relocated.FrameBefore);
            Jump(instance);
        };
        // A paused instance lays no path, as across any jump.
        if (instance.Activity != ParticleActivity::Stepping || links.empty())
        {
            jump();
            continue;
        }
        // Where the anchor would be had it not been carried: the straight path from
        // where it was to there passes the aperture it entered.
        const RelocationNote* note = NoteFor(relocated.Effect);
        if (note == nullptr)
        {
            jump();
            continue;
        }
        const Vec3d uncarried = InverseRigidMapping(note->Mapping).TransformPoint(instance.Frame.Origin);
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(links, instance.StepFrom, uncarried, LinkEntry::Sight);
        if (!through || (through->End - instance.Frame.Origin).SqrMagnitude() > kAnchorLandingMetres * kAnchorLandingMetres)
        {
            jump();
            continue;
        }
        if (!Rehome(instance, through->Link->Id, through->Entered, relocated.FrameBefore))
        {
            // Counted here alone: the jump lacks the same states its path did.
            ++Stats.RefusedCrossings;
            (void)LeaveBehindFallingAsBefore(instance, relocated.FrameBefore);
            Jump(instance);
            continue;
        }
        instance.Path = ParticleStepPath::ThroughLink;
        LinkedEntryOf(instance).Passage = { .Link = through->Link->Id,
                                            .Entered = through->Entered,
                                            .Entry = through->Crossing.Point,
                                            .Exit = through->Exit,
                                            .Back = through->Mapping.Rotation.Conjugate(),
                                            .GravityFrameBefore = relocated.FrameBefore.GravityFrame };
    }
    Relocating.clear();
}

bool ParticleRuntime::Rehome(ParticleEffectInstance& instance, LinkId link, DockSide entered,
                             const ParticleEmitterFrame& nearSide)
{
    const GravityFrame& farSideGravityFrame = instance.Frame.GravityFrame;
    const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
    // An emitter needs a state on the near side for what it holds and for what it may still spawn there.
    const auto needsNearSide = [&](std::uint32_t emitter) {
        return instance.Emitters[emitter].Count > 0
            || (instance.Emission == ParticleEmission::Playing
                && !EmissionDone(effect.Emitters[emitter], instance.Emitters[emitter], instance));
    };
    const ParticleLinkedStates none;
    const ParticleLinkedStates& existing = instance.Linked != kNoLinkedStates ? LinkedTable[instance.Linked] : none;
    std::uint32_t made = 0;
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (needsNearSide(emitter)
            && FindLinkedState(existing, emitter, link, entered, farSideGravityFrame) == kNoStateSlot)
            ++made;
    if (existing.Count + made > kMaxLinkedParticleStates)
        return false;
    // The far side's particles become the emitter's own, and its own those of the side it left.
    ParticleLinkedStates& states = LinkedEntryOf(instance);
    const DockSide back = OtherSide(entered);
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        std::uint32_t linked = FindLinkedState(states, emitter, link, entered, farSideGravityFrame);
        if (linked == kNoStateSlot)
        {
            if (!needsNearSide(emitter))
                continue;
            linked = states.Count++;
            states.States[linked] = ParticleLinkedState{
                .Link = link, .Entered = back, .Emitter = emitter, .GravityFrame = nearSide.GravityFrame, .Axis = nearSide.Axis,
                .State = {}
            };
        }
        else
        {
            states.States[linked].Entered = back;
            states.States[linked].GravityFrame = nearSide.GravityFrame;
            states.States[linked].Axis = nearSide.Axis;
        }
        SwapChains(instance.Emitters[emitter], states.States[linked].State);
        instance.Emitters[emitter].StripBroken = true;
    }
    return true;
}

std::uint32_t ParticleRuntime::LeaveBehindFallingAsBefore(ParticleEffectInstance& instance,
                                                          const ParticleEmitterFrame& before)
{
    if (instance.Space != ParticleSimulationSpace::World || FallAlike(before.GravityFrame, instance.Frame.GravityFrame))
        return 0;
    std::uint32_t notLeft = 0;
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        if (instance.Emitters[emitter].Count == 0)
            continue;
        ParticleLinkedStates& states = LinkedEntryOf(instance);
        if (states.Count == kMaxLinkedParticleStates)
        {
            ++notLeft;
            continue;
        }
        ParticleLinkedState& left = states.States[states.Count++];
        left = ParticleLinkedState{
            .Emitter = emitter, .GravityFrame = before.GravityFrame, .Axis = before.Axis, .State = {}
        };
        SwapChains(instance.Emitters[emitter], left.State);
    }
    return notLeft;
}

void ParticleRuntime::FindApertures(const ParticleEnvironment& environment, double seconds, double elapsed)
{
    const std::span<const ResolvedLink> links = environment.Links;
    if (links.empty())
        return;
    // Steps with no link active keep no speeds.
    if (!FastestKnown)
        MeasureFastest();
    constexpr float kBoundsMargin = ApertureTolerance::RectangleEdge + ApertureTolerance::PlaneSide;
    Apertures.clear();
    for (const ResolvedLink& link : links)
        for (const DockSide side : { DockSide::A, DockSide::B })
            if (Enters(kParticleLinkEntry, link, side))
            {
                const ApertureFrame& frame = side == DockSide::A ? link.FrameA : link.FrameB;
                Apertures.push_back({ .Frame = &frame, .Bounds = GrownBy(ApertureBounds(frame), kBoundsMargin) });
            }
    Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
        if (instance.Activity != ParticleActivity::Stepping || instance.Space != ParticleSimulationSpace::World)
            return;
        const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
        const float step = instance.Fresh ? 0.0f : static_cast<float>(seconds);
        const ParticleStepMotion motion =
            ParticleStepMotionOf<true>(instance, elapsed, environment, PassageOf(instance));
        const bool emits = instance.Emission == ParticleEmission::Playing && IsPresented(instance);
        bool meets = instance.Linked != kNoLinkedStates || instance.Path == ParticleStepPath::ThroughLink;
        const Gravity own = GravityIn(environment.Gravity, instance.Frame.GravityFrame);
        Aabb3d spawnPath = BoxAround(motion.From, motion.To);
        if (motion.Passage != nullptr)
        {
            spawnPath.ExpandToInclude(motion.Passage->Entry);
            spawnPath.ExpandToInclude(motion.Passage->Exit);
        }
        const auto mark = [&](const ParticleEmitterDefinition& definition, ParticleEmitterState& state,
                              const Gravity& gravity, bool spawns) {
            Aabb3d reached = state.Count > 0 ? state.Bounds : Aabb3d::Empty();
            float fastest = state.Count > 0 ? state.FastestSquared : 0.0f;
            if (spawns)
            {
                const Aabb3d spawned = GrownBy(spawnPath, definition.Shape == ParticleSpawnShape::Sphere ? definition.Radius : 0.0f);
                reached = state.Count > 0 ? reached.ExpandedToInclude(spawned) : spawned;
                fastest = std::max(fastest, FastestSpawnSquared(definition, motion));
            }
            state.FastestSquared = fastest;
            state.MeetsAperture = false;
            if (!reached.IsValid())
                return;
            const Aabb3d swept = GrownBy(reached, ParticleStepReach(definition, std::sqrt(fastest), gravity,
                                                                  environment.Wind, step)
                                                    + definition.MaxReach);
            for (const NearbyAperture& aperture : Apertures)
                if (swept.Intersects(aperture.Bounds) && BoxStraddlesAperture(*aperture.Frame, swept))
                {
                    state.MeetsAperture = true;
                    meets = true;
                    return;
                }
        };
        for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        {
            const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
            mark(definition, instance.Emitters[emitter], own,
                 emits && !EmissionDone(definition, instance.Emitters[emitter], instance));
        }
        if (instance.Linked != kNoLinkedStates)
            for (ParticleLinkedState& state : LinkedTable[instance.Linked].States
                                                  | std::views::take(LinkedTable[instance.Linked].Count))
                mark(effect.Emitters[state.Emitter], state.State,
                     GravityIn(environment.Gravity, state.GravityFrame), false);
        instance.StepsLinks = meets;
    });
}

void ParticleRuntime::FreeParticles(ParticleEffectInstance& instance)
{
    const auto free = [&](ParticleEmitterState& state) {
        for (std::uint32_t block = state.Head; block != kNoParticleBlock;)
        {
            const std::uint32_t next = Pool.NextOf(block);
            Pool.Release(block);
            block = next;
        }
        Live -= state.Count;
        state.Count = 0;
        state.Head = kNoParticleBlock;
        state.Tail = kNoParticleBlock;
        state.Bounds = Aabb3d::Empty();
    };
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        free(instance.Emitters[emitter]);
    if (instance.Linked == kNoLinkedStates)
        return;
    ParticleLinkedStates& linked = LinkedTable[instance.Linked];
    for (ParticleLinkedState& state : linked.States | std::views::take(linked.Count))
        free(state.State);
    linked.Count = 0;
    instance.Path = ParticleStepPath::Straight;
    ReleaseEmptyLinked(instance);
}

bool ParticleRuntime::Retires(const ParticleEffectInstance& instance, bool linkedLive) const
{
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (instance.Emitters[emitter].Count > 0)
            return false;
    if (linkedLive) [[unlikely]]
        for (const ParticleLinkedState& state : LinkedStatesOf(instance))
            if (state.State.Count > 0)
                return false;
    // A placed instance stays while its entity is drawn, so a finished one-shot
    // is not started again by the next sweep.
    if (instance.Kind == ParticleInstanceKind::Placed)
        return !IsPresented(instance);
    const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (!EmissionDone(effect.Emitters[emitter], instance.Emitters[emitter], instance))
            return false;
    return true;
}
