#include <particles/ParticleRuntime.h>

#include <assets/data/DataAssetCache.h>
#include <core/hash/SplitMix64.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleSampling.h>
#include <jobs/JobSystem.h>
#include <math/geometry/3d/RigidMapping.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace
{
constexpr std::uint32_t kNoEffectSlot = 0xFFFFFFFFu;
// A rate owing 36.9999999999 particles after summing many steps owes 37.
constexpr double kOwedRounding = 1.0e-9;
// A path shorter than this, in metres, casts no ray.
constexpr float kShortestSweptPath = 1.0e-5f;
// Expiry removes a particle whose age is this, whatever its lifetime.
constexpr float kRemovedAge = std::numeric_limits<float>::max();
// As kRemovedAge, for a particle that went on in another state: it did not expire.
constexpr float kCrossedAge = std::numeric_limits<float>::infinity();
// How near where the anchor is drawn its path carried through a link must land.
constexpr float kAnchorLandingMetres = 1.0e-2f;
constexpr std::uint32_t kNoState = 0xFFFFFFFFu;

ParticleLimits Normalized(ParticleLimits limits)
{
    limits.BlockSize = std::max<std::uint32_t>(limits.BlockSize, 1);
    limits.Particles = std::max(limits.Particles, limits.BlockSize);
    limits.Effects = std::max<std::uint32_t>(limits.Effects, 1);
    return limits;
}

Vec3d PointAlong(const Vec3d& from, const Vec3d& to, double fraction)
{
    const float f = static_cast<float>(std::clamp(fraction, 0.0, 1.0));
    return from + (to - from) * f;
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

Aabb3d Grown(const Aabb3d& box, float by)
{
    const Vec3d margin(by, by, by);
    return Aabb3d(box.Min - margin, box.Max + margin);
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

// What the emitter did over one step, in the space its particles are stored in.
struct EmitterMotion
{
    Vec3d From = Vec3d::Zero();
    Vec3d To = Vec3d::Zero();
    Vec3d Axis = Vec3d::Up();
    // Of the emitter over the real time between its poses; zero across a jump.
    Vec3d Velocity = Vec3d::Zero();
    // Rotates world-space acceleration into the stored space; identity for world space.
    Quatf ToStored = Quatf::Identity();
    Vec3d Wind = Vec3d::Zero();
    // Set when the path passes a link: From to its Entry on the near side, its
    // Exit to To on the far. Axis and Velocity are the far side's.
    const ParticlePathPassage* Passage = nullptr;
};

// What one emitter may spend on contacts in a step, and where its contact effects go.
struct EmitterContacts
{
    // Null when the emitter does not collide.
    const PhysicsQueries* Queries = nullptr;
    PhysicsQueryFilter Filter;
    std::uint32_t Rays = 0;
    std::uint32_t Cast = 0;
    DataAssetHandle Effect;
    // Named by the emitter but not resident, or endless.
    bool EffectUnresolved = false;
    std::uint8_t EffectDepth = 0;
    std::uint64_t InstanceSeed = 0;
    std::vector<ParticleSpawnRequest>* Requests = nullptr;
    std::size_t RequestLimit = 0;
    std::uint32_t* EffectsLeft = nullptr;
};

enum class ContactOutcome : std::uint8_t
{
    Moving,
    Resting,
    Destroyed,
};

EmitterMotion MotionOf(const ParticleEffectInstance& instance, double elapsed, const Vec3d& wind)
{
    EmitterMotion motion;
    motion.Wind = wind;
    if (instance.Space != ParticleSimulationSpace::World)
    {
        motion.ToStored = instance.Frame.Rotation.Conjugate();
        return motion;
    }
    motion.From = instance.StepFrom;
    motion.To = instance.Frame.Origin;
    motion.Axis = instance.Frame.Axis;
    Vec3d travelled = motion.To - motion.From;
    if (instance.Path == ParticleStepPath::ThroughLink) [[unlikely]]
    {
        motion.Passage = &instance.Passage;
        const Vec3d nearLeg = instance.Passage.Entry - motion.From;
        travelled = instance.Passage.Back.Conjugate().RotateVector(nearLeg) + (motion.To - instance.Passage.Exit);
    }
    if (!instance.Fresh && elapsed > 0.0)
        motion.Velocity = travelled * static_cast<float>(1.0 / elapsed);
    return motion;
}

float FastestSpawnSquared(const ParticleEmitterDefinition& definition, const EmitterMotion& motion)
{
    const float start = definition.Speed.Max + motion.Velocity.Magnitude() * definition.InheritVelocity;
    return start * start;
}

float PathLength(const EmitterMotion& motion)
{
    if (motion.Passage == nullptr)
        return (motion.To - motion.From).Magnitude();
    return (motion.Passage->Entry - motion.From).Magnitude() + (motion.To - motion.Passage->Exit).Magnitude();
}

// Where the emitter was `fraction` of the way along its path, and whether that is before the link it passed.
struct PathPoint
{
    Vec3d Origin = Vec3d::Zero();
    bool NearSide = false;
};

PathPoint PointOnPath(const EmitterMotion& motion, double fraction)
{
    if (motion.Passage == nullptr)
        return { PointAlong(motion.From, motion.To, fraction), false };
    const double nearLength = (motion.Passage->Entry - motion.From).Magnitude();
    const double farLength = (motion.To - motion.Passage->Exit).Magnitude();
    const double along = std::clamp(fraction, 0.0, 1.0) * (nearLength + farLength);
    if (along < nearLength)
        return { PointAlong(motion.From, motion.Passage->Entry, along / nearLength), true };
    return { farLength > 0.0 ? PointAlong(motion.Passage->Exit, motion.To, (along - nearLength) / farLength)
                             : motion.To,
             false };
}

struct ParticleRecord
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
    float Age = 0.0f;
    float InverseLifetime = 0.0f;
    float RestAge = kParticleMoving;
    std::uint32_t Seed = 0;
};

void GrowTail(ParticleBlockPool& pool, ParticleEmitterState& state, std::uint32_t block)
{
    pool.PreviousOf(block) = state.Tail;
    if (state.Tail == kNoParticleBlock)
        state.Head = block;
    else
        pool.NextOf(state.Tail) = block;
    state.Tail = block;
}

void PopTail(ParticleBlockPool& pool, ParticleEmitterState& state)
{
    const std::uint32_t emptied = state.Tail;
    state.Tail = pool.PreviousOf(emptied);
    if (state.Tail == kNoParticleBlock)
        state.Head = kNoParticleBlock;
    else
        pool.NextOf(state.Tail) = kNoParticleBlock;
    pool.Release(emptied);
}

// Appends a particle to a chain: false, and nothing changed, when it needs a block and the pool has none.
bool Append(ParticleBlockPool& pool, const ParticleColumns& columns, ParticleEmitterState& state,
            const ParticleRecord& particle)
{
    const std::uint32_t row = state.Count % pool.BlockSize();
    if (row == 0)
    {
        const std::uint32_t block = pool.Acquire();
        if (block == kNoParticleBlock)
            return false;
        GrowTail(pool, state, block);
    }
    const std::size_t index = pool.First(state.Tail) + row;
    columns.PositionX[index] = particle.Position.X;
    columns.PositionY[index] = particle.Position.Y;
    columns.PositionZ[index] = particle.Position.Z;
    columns.VelocityX[index] = particle.Velocity.X;
    columns.VelocityY[index] = particle.Velocity.Y;
    columns.VelocityZ[index] = particle.Velocity.Z;
    columns.Age[index] = particle.Age;
    columns.InverseLifetime[index] = particle.InverseLifetime;
    columns.RestAge[index] = particle.RestAge;
    columns.Seed[index] = particle.Seed;
    columns.StartsStrip[index] = state.StripBroken ? 1 : 0;
    state.StripBroken = false;
    ++state.Count;
    return true;
}

std::uint32_t FindLinked(const ParticleEffectInstance& instance, std::uint32_t emitter, LinkId link, DockSide entered)
{
    for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
    {
        const ParticleLinkedState& state = instance.Linked[linked];
        if (state.Emitter == emitter && state.Link == link && state.Entered == entered)
            return linked;
    }
    return kNoState;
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

// The links an instance's particles may pass in an update and the states they go on in,
// as slots: each emitter's own, then the linked states (docs/particles/runtime.md, "Through a link").
class InstanceLinks
{
public:
    static constexpr std::uint32_t kStates = kMaxParticleEmitters + kMaxLinkedParticleStates;

    InstanceLinks(std::span<const ResolvedLink> links, const LocalCollisionSets* sets, ParticleEffectInstance& instance,
                  ParticleBlockPool& pool)
        : Links(links)
        , Sets(sets)
        , Instance(instance)
        , Pool(pool)
        , Columns(pool.Columns())
    {
        Arrivals.fill(Aabb3d::Empty());
    }

    std::span<const ResolvedLink> Links;
    const LocalCollisionSets* Sets = nullptr;

    [[nodiscard]] ParticleEmitterState& State(std::uint32_t slot)
    {
        return slot < kMaxParticleEmitters ? Instance.Emitters[slot] : Instance.Linked[slot - kMaxParticleEmitters].State;
    }

    [[nodiscard]] std::optional<LinkContinuation> Ahead(const Vec3d& from, const Vec3d& to) const
    {
        return ContinueThroughLinks(Links, from, to, LinkEntry::Shown);
    }

    // Its emitter's own state back through the link that brought it, else the linked state
    // for that link and side, made when first needed; kNoState past kMaxLinkedParticleStates.
    [[nodiscard]] std::uint32_t Destination(std::uint32_t from, const LinkContinuation& through)
    {
        std::uint32_t emitter = from;
        if (from >= kMaxParticleEmitters)
        {
            const ParticleLinkedState& state = Instance.Linked[from - kMaxParticleEmitters];
            emitter = state.Emitter;
            if (state.Link == through.Link->Id && state.Entered == OtherSide(through.Entered))
                return emitter;
        }
        const std::uint32_t found = FindLinked(Instance, emitter, through.Link->Id, through.Entered);
        if (found != kNoState)
            return kMaxParticleEmitters + found;
        if (Instance.LinkedCount == kMaxLinkedParticleStates)
            return kNoState;
        Instance.Linked[Instance.LinkedCount] = ParticleLinkedState{
            .Link = through.Link->Id, .Entered = through.Entered, .Emitter = emitter, .State = { .StripBroken = true }
        };
        return kMaxParticleEmitters + Instance.LinkedCount++;
    }

    // Appends a particle to a slot's chain, its bounds grown by it: false when the pool has no block.
    [[nodiscard]] bool Arrive(std::uint32_t slot, const ParticleRecord& particle)
    {
        ParticleEmitterState& state = State(slot);
        if (!Append(Pool, Columns, state, particle))
            return false;
        state.FastestSquared = std::max(state.FastestSquared, particle.Velocity.SqrMagnitude());
        Aabb3d& bounds = Stepped[slot] ? state.Bounds : Arrivals[slot];
        bounds.ExpandToInclude(particle.Position);
        return true;
    }

    // What arrived in a slot before it stepped, which its step did not move; it is stepped now.
    [[nodiscard]] Aabb3d Stepping(std::uint32_t slot)
    {
        Stepped[slot] = true;
        return Arrivals[slot];
    }

private:
    ParticleEffectInstance& Instance;
    ParticleBlockPool& Pool;
    ParticleColumns Columns;
    std::array<Aabb3d, kStates> Arrivals{};
    std::array<bool, kStates> Stepped{};
};

// Where a particle crossing a link in its step goes on: the slot, and the link
// whose exit it continues from.
struct ParticlePassing
{
    std::uint32_t From = kNoState;
    std::uint32_t To = kNoState;
    const ResolvedLink* Link = nullptr;
    DockSide Entered = DockSide::A;
};

struct ParticleFlight
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
};

bool Collides(const ParticleEffectInstance& instance, const ParticleEmitterDefinition& definition,
              const ParticleEnvironment& environment)
{
    return instance.Space == ParticleSimulationSpace::World && definition.Collision.Enabled
        && environment.Collision != nullptr;
}

// Advances one emitter: moves its particles, retires the expired, and spawns what
// its bursts, rate and distance owe over the step, each new particle where the
// emitter was at its spawn instant and aged by the rest of the step.
class EmitterStep
{
public:
    EmitterStep(ParticleBlockPool& pool, ParticleUpdateStats& stats, std::uint32_t& live,
                const ParticleEmitterDefinition& definition, ParticleEmitterState& state, std::uint64_t effectSeed,
                std::uint32_t emitter, const EmitterMotion& motion, EmitterContacts& contacts)
        : Pool(pool)
        , Stats(stats)
        , Live(live)
        , Definition(definition)
        , State(state)
        , EffectSeed(effectSeed)
        , Emitter(emitter)
        , Motion(motion)
        , Contacts(contacts)
        , Acceleration(motion.ToStored.RotateVector(definition.Acceleration
                                                    + motion.Wind * (definition.Drag * definition.WindResponse)))
        , Columns(pool.Columns())
        , BlockSize(pool.BlockSize())
    {
    }

    // The links its particles may pass, as the state in `slot`; `nearSide`, when
    // set, the slot its spawns before the link its emitter passed go to.
    void PassLinks(InstanceLinks& links, std::uint32_t slot, std::uint32_t nearSide)
    {
        Links = &links;
        Slot = slot;
        NearSide = nearSide;
        Crosses = State.MeetsAperture;
    }

    // `movedAhead` holds what workers already moved its particles to this
    // update, or is null when the step moves its first `moving` particles itself.
    void Run(double seconds, bool emitting, double emissionScale, const ParticleMovedBounds* movedAhead,
             std::uint32_t moving)
    {
        StepSeconds = seconds;
        EmissionScale = emissionScale;
        if (movedAhead != nullptr)
        {
            Lowest = movedAhead->Lowest;
            Highest = movedAhead->Highest;
        }
        else
            MoveFrom(static_cast<float>(seconds), State.Head, moving);
        if (Definition.Render == ParticleRenderMode::Ribbon)
            ExpireInOrder();
        else
            Expire();
        if (emitting)
        {
            Emit(seconds);
            State.FastestSquared = std::max(State.FastestSquared, FastestSpawnSquared(Definition, Motion));
        }
        Aabb3d bounds = Lowest.X <= Highest.X ? Aabb3d(Lowest, Highest) : Aabb3d::Empty();
        if (Links != nullptr)
            bounds = bounds.ExpandedToInclude(Links->Stepping(Slot));
        State.Bounds = bounds;
        if (State.Count == 0)
            State.FastestSquared = 0.0f;
    }

    // Moves `count` particles from the start of `block` on, and grows only
    // its own bounds: what moving touches is those particles alone.
    ParticleMovedBounds MoveFrom(float seconds, std::uint32_t block, std::uint32_t count)
    {
        if (Contacts.Queries == nullptr && Definition.Turbulence <= 0.0f && !Crosses)
            Move(seconds, block, count);
        else
            MoveEach(seconds, block, count);
        return { Lowest, Highest };
    }

private:
    void Move(float seconds, std::uint32_t firstBlock, std::uint32_t remaining)
    {
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, seconds);
        const Vec3d a = Acceleration;
        for (std::uint32_t block = firstBlock; remaining > 0; block = Pool.NextOf(block))
        {
            const std::size_t first = Pool.First(block);
            const std::uint32_t count = std::min(remaining, BlockSize);
            float* px = Columns.PositionX + first;
            float* py = Columns.PositionY + first;
            float* pz = Columns.PositionZ + first;
            float* vx = Columns.VelocityX + first;
            float* vy = Columns.VelocityY + first;
            float* vz = Columns.VelocityZ + first;
            float* age = Columns.Age + first;
            float lowX = Lowest.X, lowY = Lowest.Y, lowZ = Lowest.Z;
            float highX = Highest.X, highY = Highest.Y, highZ = Highest.Z;
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const float x0 = vx[i];
                const float y0 = vy[i];
                const float z0 = vz[i];
                px[i] += x0 * motion.VelocityGain + a.X * motion.AccelerationGain;
                py[i] += y0 * motion.VelocityGain + a.Y * motion.AccelerationGain;
                pz[i] += z0 * motion.VelocityGain + a.Z * motion.AccelerationGain;
                vx[i] = x0 * motion.Decay + a.X * motion.VelocityGain;
                vy[i] = y0 * motion.Decay + a.Y * motion.VelocityGain;
                vz[i] = z0 * motion.Decay + a.Z * motion.VelocityGain;
                age[i] += seconds;
                lowX = std::min(lowX, px[i]);
                lowY = std::min(lowY, py[i]);
                lowZ = std::min(lowZ, pz[i]);
                highX = std::max(highX, px[i]);
                highY = std::max(highY, py[i]);
                highZ = std::max(highZ, pz[i]);
            }
            Lowest = Vec3d(lowX, lowY, lowZ);
            Highest = Vec3d(highX, highY, highZ);
            remaining -= count;
        }
    }

    // One particle at a time, for what the plain loop cannot do: wander, sweep
    // its path for surfaces, pass through links, and leave alone what has come to rest.
    void MoveEach(float seconds, std::uint32_t firstBlock, std::uint32_t remaining)
    {
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, seconds);
        const bool turbulent = Definition.Turbulence > 0.0f;
        for (std::uint32_t block = firstBlock; remaining > 0; block = Pool.NextOf(block))
        {
            const std::size_t first = Pool.First(block);
            const std::uint32_t count = std::min(remaining, BlockSize);
            for (std::size_t p = first; p < first + count; ++p)
            {
                const Vec3d from(Columns.PositionX[p], Columns.PositionY[p], Columns.PositionZ[p]);
                const float age = Columns.Age[p];
                const float endAge = age + seconds;
                Columns.Age[p] = endAge;
                if (Columns.RestAge[p] != kParticleMoving)
                {
                    Include(from);
                    continue;
                }
                const std::uint32_t seed = Columns.Seed[p];
                const Vec3d start(Columns.VelocityX[p], Columns.VelocityY[p], Columns.VelocityZ[p]);
                Vec3d to = from + start * motion.VelocityGain + Acceleration * motion.AccelerationGain;
                Vec3d velocity = start * motion.Decay + Acceleration * motion.VelocityGain;
                if (turbulent)
                    to += ParticleTurbulenceBetween(Definition, seed, age, endAge);
                // One that expires in this step goes nowhere.
                ParticlePassing passing{ .From = Slot };
                ParticlePassing* passes =
                    Crosses && endAge * Columns.InverseLifetime[p] < 1.0f ? &passing : nullptr;
                ContactOutcome outcome = ContactOutcome::Moving;
                if (Contacts.Queries != nullptr)
                {
                    const float radius = ContactRadius(seed, endAge * Columns.InverseLifetime[p]);
                    outcome = Sweep(seed, radius, from, to, velocity, passes);
                }
                else if (passes != nullptr)
                    outcome = FlyThrough(seed, age, seconds, from, start, to, velocity, passing);
                if (outcome == ContactOutcome::Destroyed)
                {
                    Columns.Age[p] = kRemovedAge;
                    continue;
                }
                // It came to rest somewhere inside the step; the step's end is close enough.
                if (outcome == ContactOutcome::Resting)
                    Columns.RestAge[p] = endAge;
                if (passing.To != kNoState)
                {
                    const bool arrived = Links->Arrive(passing.To, { .Position = to,
                                                                     .Velocity = velocity,
                                                                     .Age = endAge,
                                                                     .InverseLifetime = Columns.InverseLifetime[p],
                                                                     .RestAge = Columns.RestAge[p],
                                                                     .Seed = seed });
                    // With no block for it on the far side, it expires at the aperture.
                    Columns.Age[p] = arrived ? kCrossedAge : kRemovedAge;
                    ++(arrived ? Stats.Crossings : Stats.RefusedParticles);
                    continue;
                }
                Columns.PositionX[p] = to.X;
                Columns.PositionY[p] = to.Y;
                Columns.PositionZ[p] = to.Z;
                Columns.VelocityX[p] = velocity.X;
                Columns.VelocityY[p] = velocity.Y;
                Columns.VelocityZ[p] = velocity.Z;
                Include(to);
            }
            remaining -= count;
        }
    }

    // How far a particle's surface reaches from its centre when it strikes:
    // half its size then. A flat quad lies in the plane of the floor it rests on.
    [[nodiscard]] float ContactRadius(std::uint32_t seed, float life) const
    {
        if (Definition.Render == ParticleRenderMode::Billboard && Definition.Facing == ParticleFacing::Flat)
            return 0.0f;
        return ParticleHalfSize(Definition, seed, life);
    }

    // Moves `to` and `velocity` to where the path's contacts leave them, a bounce at a
    // time, its surface `radius` from its centre (docs/particles/runtime.md, "Collision").
    // With `passing`, the path goes on through the first link it reaches before a
    // contact, and its rest is swept from the other aperture.
    ContactOutcome Sweep(std::uint32_t seed, float radius, Vec3d from, Vec3d& to, Vec3d& velocity,
                         ParticlePassing* passing)
    {
        const ParticleCollisionDefinition& collision = Definition.Collision;
        for (std::uint32_t bounce = 0;;)
        {
            const Vec3d path = to - from;
            const float length = path.Magnitude();
            if (length <= kShortestSweptPath)
                return ContactOutcome::Moving;
            if (bounce == collision.BouncesPerStep)
            {
                // Its bounces for this step are spent: it waits at its last contact.
                to = from;
                return ContactOutcome::Moving;
            }
            std::optional<LinkContinuation> through;
            if (passing != nullptr && passing->To == kNoState)
                through = Links->Ahead(from, to);
            if (Contacts.Cast == Contacts.Rays)
            {
                ++Stats.RaysRefused;
                if (collision.OutOfRays == ParticleRayShortfall::Skip)
                    return through && !Carry(*through, from, to, velocity, *passing) ? ContactOutcome::Destroyed
                                                                                     : ContactOutcome::Moving;
                ++Stats.DestroyedOutOfRays;
                return ContactOutcome::Destroyed;
            }
            ++Contacts.Cast;
            ++Stats.RaysCast;
            const Vec3d direction = path * (1.0f / length);
            const RaycastHit hit = Cast(from, direction, length + radius, passing);
            // A ray leaving a surface, as one starting inside a solid does, is no contact.
            const bool meets = hit.Hit && path.Dot(hit.Normal) < 0.0f;
            const Vec3d normal = hit.Normal;
            // Where the centre is when its surface touches the struck surface's
            // plane, or where it starts if it is nearer than its radius already.
            const float facing = meets ? -direction.Dot(normal) : 1.0f;
            const float reached = meets ? std::max(hit.Distance - radius / facing, 0.0f) : length;
            if (through && reached >= through->Crossing.Fraction * length)
            {
                // It reaches the aperture first: the rest of its path goes on from the other.
                if (!Carry(*through, from, to, velocity, *passing))
                    return ContactOutcome::Destroyed;
                continue;
            }
            if (!meets)
                return ContactOutcome::Moving;
            ++Stats.Collisions;
            ++bounce;
            const float clearance = (hit.Distance - reached) * facing;
            const Vec3d struck = from + direction * reached;
            const Vec3d surface = struck + normal * (kParticleContactSeparation - clearance);
            const Vec3d contact = struck + normal * (std::max(radius - clearance, 0.0f) + kParticleContactSeparation);
            const float inward = -velocity.Dot(normal);
            const float settling = kParticleRestSpeed + std::abs(Acceleration.Dot(normal)) * static_cast<float>(StepSeconds);
            if (collision.Response != ParticleContactResponse::Bounce || inward > settling)
                RequestContactEffect(seed, surface, normal);
            if (collision.Response == ParticleContactResponse::Destroy)
                return ContactOutcome::Destroyed;
            if (collision.Response == ParticleContactResponse::Stop
                || std::max(inward, 0.0f) * collision.Restitution <= settling)
            {
                to = contact;
                velocity = Vec3d::Zero();
                return ContactOutcome::Resting;
            }
            velocity = Rebound(velocity, normal);
            const Vec3d past = Rebound(to - struck, normal);
            from = contact;
            to = contact + past;
        }
    }

    // On from the exit of the link a particle passed this step, or, near an aperture,
    // up to it: what lies past an aperture is met from the other side once crossed.
    [[nodiscard]] RaycastHit Cast(const Vec3d& from, const Vec3d& direction, float length,
                                  const ParticlePassing* passing) const
    {
        if (passing != nullptr && passing->Link != nullptr)
            return RaycastFromLinkExit(*Contacts.Queries, *passing->Link, passing->Entered, Links->Sets, from,
                                       direction, length, Contacts.Filter)
                .Hit;
        if (!Crosses)
            return Contacts.Queries->Raycast(from, direction, length, Contacts.Filter);
        const LinkedRaycastHit ahead =
            RaycastThroughLinks(*Contacts.Queries, Links->Links, Links->Sets, from, direction, length, Contacts.Filter);
        return ahead.Through ? RaycastHit{} : ahead.Hit;
    }

    // A colliding particle's path is a chord already: its rest is carried through the
    // mapping, as a bounce reflects it. False, counted, when it has nowhere to go on in.
    bool Carry(const LinkContinuation& through, Vec3d& from, Vec3d& to, Vec3d& velocity, ParticlePassing& passing)
    {
        passing.To = Links->Destination(passing.From, through);
        if (passing.To == kNoState)
        {
            ++Stats.RefusedCrossings;
            return false;
        }
        passing.Link = through.Link;
        passing.Entered = through.Entered;
        from = through.Exit;
        to = through.End;
        velocity = through.Mapping.Rotation.RotateVector(velocity);
        return true;
    }

    // Flown exactly to where its chord crosses, carried through the mapping, then flown the
    // rest of the step under world-space acceleration. Destroyed, counted, with nowhere to go.
    ContactOutcome FlyThrough(std::uint32_t seed, float age, float seconds, const Vec3d& from, const Vec3d& start,
                              Vec3d& to, Vec3d& velocity, ParticlePassing& passing)
    {
        const std::optional<LinkContinuation> through = Links->Ahead(from, to);
        if (!through)
            return ContactOutcome::Moving;
        passing.To = Links->Destination(passing.From, *through);
        if (passing.To == kNoState)
        {
            ++Stats.RefusedCrossings;
            return ContactOutcome::Destroyed;
        }
        const float before = through->Crossing.Fraction * seconds;
        const ParticleFlight near = Fly(from, start, seed, age, before);
        const ParticleFlight far = Fly(through->Mapping.TransformPoint(near.Position),
                                       through->Mapping.Rotation.RotateVector(near.Velocity), seed, age + before,
                                       seconds - before);
        to = far.Position;
        velocity = far.Velocity;
        return ContactOutcome::Moving;
    }

    [[nodiscard]] ParticleFlight Fly(const Vec3d& from, const Vec3d& velocity, std::uint32_t seed, float age,
                                     float seconds) const
    {
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, seconds);
        ParticleFlight flight{ from + velocity * motion.VelocityGain + Acceleration * motion.AccelerationGain,
                               velocity * motion.Decay + Acceleration * motion.VelocityGain };
        if (Definition.Turbulence > 0.0f)
            flight.Position += ParticleTurbulenceBetween(Definition, seed, age, age + seconds);
        return flight;
    }

    // Reflected off the plane of `normal`: restitution of the part into it kept,
    // friction of the part along it lost.
    [[nodiscard]] Vec3d Rebound(const Vec3d& value, const Vec3d& normal) const
    {
        const Vec3d into = normal * value.Dot(normal);
        return (value - into) * (1.0f - Definition.Collision.Friction) - into * Definition.Collision.Restitution;
    }

    void RequestContactEffect(std::uint32_t seed, const Vec3d& point, const Vec3d& normal)
    {
        if (!Contacts.Effect.IsValid())
        {
            Stats.UnresolvedEffects += Contacts.EffectUnresolved ? 1 : 0;
            return;
        }
        if (ParticleUnit(seed, ParticleDraw::ContactEffect) >= Definition.Collision.ContactChance)
            return;
        if (Contacts.EffectDepth > kMaxParticleEffectDepth || *Contacts.EffectsLeft == 0
            || Contacts.Requests->size() >= Contacts.RequestLimit)
        {
            ++Stats.RefusedContactEffects;
            return;
        }
        std::uint64_t mixed = Contacts.InstanceSeed ^ (static_cast<std::uint64_t>(seed) << 32 | Emitter);
        const std::uint64_t contactSeed = SplitMix64(mixed);
        --*Contacts.EffectsLeft;
        ++Stats.ContactEffects;
        Contacts.Requests->push_back({ .Effect = Contacts.Effect,
                                       .Point = point,
                                       .Normal = normal,
                                       .Seed = contactSeed != 0 ? contactSeed : 1,
                                       .Depth = Contacts.EffectDepth });
    }

    void Include(const Vec3d& position)
    {
        Lowest = Vec3d(std::min(Lowest.X, position.X), std::min(Lowest.Y, position.Y), std::min(Lowest.Z, position.Z));
        Highest = Vec3d(std::max(Highest.X, position.X), std::max(Highest.Y, position.Y),
                        std::max(Highest.Z, position.Z));
    }

    void Remove(std::size_t index)
    {
        if (Columns.Age[index] == kCrossedAge)
            return;
        --Live;
        ++Stats.Expired;
    }

    // Swap-removal: the last particle fills each expired one's place and is
    // tested in turn, so neighbouring expiries and the last expiring are one case.
    void Expire()
    {
        std::uint32_t block = State.Head;
        std::uint32_t blockFirst = 0;
        for (std::uint32_t i = 0; i < State.Count;)
        {
            if (i - blockFirst == BlockSize)
            {
                block = Pool.NextOf(block);
                blockFirst += BlockSize;
            }
            const std::size_t index = Pool.First(block) + (i - blockFirst);
            if (Columns.Age[index] * Columns.InverseLifetime[index] < 1.0f)
            {
                ++i;
                continue;
            }
            Remove(index);
            const std::size_t last = Pool.First(State.Tail) + (State.Count - 1) % BlockSize;
            if (last != index)
                Pool.Move(last, index);
            --State.Count;
            if (State.Count % BlockSize == 0)
                PopTail(Pool, State);
        }
    }

    // Keeps the survivors in the order they spawned, which a ribbon is drawn
    // through: each moves down over the expired before it. A strip's start on an
    // expired particle passes to the next survivor, or to the next spawn.
    void ExpireInOrder()
    {
        const std::uint32_t held = BlocksFor(State.Count);
        std::uint32_t readBlock = State.Head;
        std::uint32_t readFirst = 0;
        std::uint32_t writeBlock = State.Head;
        std::uint32_t writeFirst = 0;
        std::uint32_t kept = 0;
        bool startsStrip = false;
        for (std::uint32_t i = 0; i < State.Count; ++i)
        {
            if (i - readFirst == BlockSize)
            {
                readBlock = Pool.NextOf(readBlock);
                readFirst += BlockSize;
            }
            const std::size_t from = Pool.First(readBlock) + (i - readFirst);
            if (Columns.Age[from] * Columns.InverseLifetime[from] >= 1.0f)
            {
                startsStrip = startsStrip || Columns.StartsStrip[from] != 0;
                Remove(from);
                continue;
            }
            if (kept - writeFirst == BlockSize)
            {
                writeBlock = Pool.NextOf(writeBlock);
                writeFirst += BlockSize;
            }
            const std::size_t to = Pool.First(writeBlock) + (kept - writeFirst);
            if (to != from)
                Pool.Move(from, to);
            if (startsStrip)
                Columns.StartsStrip[to] = 1;
            startsStrip = false;
            ++kept;
        }
        State.StripBroken = State.StripBroken || startsStrip;
        State.Count = kept;
        for (std::uint32_t blocks = held; blocks > BlocksFor(kept); --blocks)
            PopTail(Pool, State);
    }

    [[nodiscard]] std::uint32_t BlocksFor(std::uint32_t particles) const
    {
        return (particles + BlockSize - 1) / BlockSize;
    }

    // Emission time runs from the end of the delay; a loop's cycles each repeat
    // its bursts and keep its window open.
    void Emit(double seconds)
    {
        StepStart = State.Age;
        StepEnd = StepStart + seconds;
        State.Age = StepEnd;
        const double delay = Definition.Delay;
        if (StepEnd < delay)
            return;
        const double from = std::max(StepStart, delay) - delay;
        const double to = StepEnd - delay;
        if (!Definition.Loop)
        {
            const double window = Definition.Duration > 0.0f ? static_cast<double>(Definition.Duration)
                                                              : std::numeric_limits<double>::infinity();
            EmitWithin(from, to, 0.0, window);
            return;
        }
        const double cycle = Definition.Duration;
        for (double at = from;;)
        {
            const double cycleStart = State.Cycle * cycle;
            const double cycleEnd = cycleStart + cycle;
            EmitWithin(at, std::min(to, cycleEnd), cycleStart, cycle);
            if (to < cycleEnd)
                return;
            ++State.Cycle;
            State.NextBurst = 0;
            at = cycleEnd;
        }
    }

    // Emission time [from, to] of the window [windowStart, windowStart + window).
    void EmitWithin(double from, double to, double windowStart, double window)
    {
        const std::vector<ParticleBurst>& bursts = Definition.Bursts;
        while (State.NextBurst < bursts.size() && windowStart + bursts[State.NextBurst].Time <= to)
        {
            const ParticleBurst& burst = bursts[State.NextBurst++];
            for (std::uint32_t k = 0; k < burst.Count; ++k)
                Spawn(AgeAt(windowStart + burst.Time));
        }
        const double low = std::max(from, windowStart);
        const double high = std::min(to, windowStart + window);
        if (high <= low)
            return;
        if (Definition.Rate > 0.0f && EmissionScale > 0.0)
        {
            const double rate = Definition.Rate * EmissionScale;
            const double owed = State.RateCarry + rate * (high - low);
            const double whole = std::floor(owed + kOwedRounding);
            for (double j = 1.0; j <= whole; j += 1.0)
                Spawn(AgeAt(low + (j - State.RateCarry) / rate));
            State.RateCarry = owed - whole;
        }
        const double distance = static_cast<double>(PathLength(Motion));
        if (Definition.PerMetre > 0.0f && EmissionScale > 0.0 && StepSeconds > 0.0 && distance > 0.0)
        {
            // The part of the step inside the window is the part of the path travelled in it.
            const double delay = Definition.Delay;
            const double first = std::clamp((delay + low - StepStart) / StepSeconds, 0.0, 1.0);
            const double last = std::clamp((delay + high - StepStart) / StepSeconds, 0.0, 1.0);
            const double perPath = Definition.PerMetre * EmissionScale * distance;
            const double owed = State.DistanceCarry + perPath * (last - first);
            const double whole = std::floor(owed + kOwedRounding);
            for (double j = 1.0; j <= whole; j += 1.0)
                Spawn(StepSeconds * (1.0 - (first + (j - State.DistanceCarry) / perPath)));
            State.DistanceCarry = owed - whole;
        }
    }

    [[nodiscard]] double AgeAt(double emissionTime) const
    {
        return std::max(0.0, StepEnd - (Definition.Delay + emissionTime));
    }

    void Spawn(double spawnAge)
    {
        const float age = static_cast<float>(spawnAge);
        const std::uint32_t seed = ParticleSeed(EffectSeed, Emitter, State.SpawnSerial++);
        if (State.Count >= Definition.MaxParticles)
        {
            ++Stats.Capped;
            return;
        }
        const double fraction = StepSeconds > 0.0 ? 1.0 - spawnAge / StepSeconds : 1.0;
        PathPoint at{ PointAlong(Motion.From, Motion.To, fraction), false };
        Vec3d axis = Motion.Axis;
        Vec3d inherited = Motion.Velocity;
        if (Motion.Passage != nullptr) [[unlikely]]
        {
            at = PointOnPath(Motion, fraction);
            // Spawned before the link its emitter passed, it is in the near side's space.
            if (at.NearSide)
            {
                axis = Motion.Passage->Back.RotateVector(axis);
                inherited = Motion.Passage->Back.RotateVector(inherited);
            }
        }
        const ParticleSpawnSample sample = SampleParticleSpawn(Definition, axis, seed);
        const float inverseLifetime = 1.0f / sample.Lifetime;
        if (age * inverseLifetime >= 1.0f)
        {
            ++Stats.Spawned;
            ++Stats.Expired;
            return;
        }
        const bool nearSide = at.NearSide && NearSide != kNoState;
        const ParticleEmitterState& into = nearSide ? Links->State(NearSide) : State;
        if (into.Count % BlockSize == 0 && Pool.FreeBlocks() == 0)
        {
            ++Stats.RefusedParticles;
            return;
        }
        ++Stats.Spawned;
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, age);
        const Vec3d a = Acceleration;
        const Vec3d start = sample.Velocity + inherited * Definition.InheritVelocity;
        const Vec3d spawned = at.Origin + sample.Offset;
        Vec3d position = spawned + start * motion.VelocityGain + a * motion.AccelerationGain;
        Vec3d velocity = start * motion.Decay + a * motion.VelocityGain;
        if (Definition.Turbulence > 0.0f)
            position += ParticleTurbulenceBetween(Definition, seed, 0.0f, age);
        ParticlePassing passing{ .From = nearSide ? NearSide : Slot };
        ContactOutcome outcome = ContactOutcome::Moving;
        if (Contacts.Queries != nullptr)
            outcome = Sweep(seed, ContactRadius(seed, age * inverseLifetime), spawned, position, velocity,
                            Crosses ? &passing : nullptr);
        else if (Crosses)
            outcome = FlyThrough(seed, 0.0f, age, spawned, start, position, velocity, passing);
        if (outcome == ContactOutcome::Destroyed)
        {
            ++Stats.Expired;
            return;
        }
        const ParticleRecord particle{ .Position = position,
                                       .Velocity = velocity,
                                       .Age = age,
                                       .InverseLifetime = inverseLifetime,
                                       .RestAge = outcome == ContactOutcome::Resting ? age : kParticleMoving,
                                       .Seed = seed };
        const std::uint32_t goesTo = passing.To != kNoState ? passing.To : passing.From;
        const bool own = Links == nullptr || goesTo == Slot;
        // Only a crossing can need a block the check above did not ask for.
        if (!(own ? Append(Pool, Columns, State, particle) : Links->Arrive(goesTo, particle)))
        {
            --Stats.Spawned;
            ++Stats.RefusedParticles;
            return;
        }
        if (own)
            Include(position);
        Stats.Crossings += passing.To != kNoState ? 1 : 0;
        ++Live;
    }

    ParticleBlockPool& Pool;
    ParticleUpdateStats& Stats;
    std::uint32_t& Live;
    const ParticleEmitterDefinition& Definition;
    ParticleEmitterState& State;
    std::uint64_t EffectSeed;
    std::uint32_t Emitter;
    const EmitterMotion& Motion;
    EmitterContacts& Contacts;
    Vec3d Acceleration;
    ParticleColumns Columns;
    std::uint32_t BlockSize;
    double StepSeconds = 0.0;
    double EmissionScale = 1.0;
    double StepStart = 0.0;
    double StepEnd = 0.0;
    Vec3d Lowest = ParticleMovedBounds{}.Lowest;
    Vec3d Highest = ParticleMovedBounds{}.Highest;
    // Null unless links are active for a world-space instance.
    InstanceLinks* Links = nullptr;
    std::uint32_t Slot = 0;
    std::uint32_t NearSide = kNoState;
    bool Crosses = false;
};
} // namespace

ParticleRuntime::ParticleRuntime(const ParticleLimits& limits)
    : Bounds(Normalized(limits))
    , Pool(Bounds.BlockSize, (Bounds.Particles + Bounds.BlockSize - 1) / Bounds.BlockSize)
{
    Requests.reserve(Bounds.SpawnRequests);
    Effects.reserve(Bounds.Effects);
    FreeEffectSlots.reserve(Bounds.Effects);
    StartedThisFrame.reserve(Bounds.SpawnRequests);
    Retiring.reserve(Bounds.Effects);
    Placed.reserve(Bounds.Effects);
    Relocating.reserve(Bounds.Effects);
}

ParticleRuntime::~ParticleRuntime() = default;

bool ParticleRuntime::Enqueue(const ParticleSpawnRequest& request)
{
    if (Requests.size() >= Bounds.SpawnRequests)
    {
        ++RefusedRequestsSinceUpdate;
        return false;
    }
    Requests.push_back(request);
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
    MoveAhead(step, elapsed, environment);
    Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
        if (instance.Activity == ParticleActivity::Stepping)
            Step(instance, step, elapsed, environment);
    });

    Retiring.clear();
    Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
        if (Retires(instance))
            Retiring.push_back(handle);
    });
    for (const ParticleEffectHandle handle : Retiring)
        if (Destroy(handle))
            ++Stats.EffectsRetired;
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
    instance.Kind = request.Kind;
    instance.Space = request.Space;
    instance.OnRelease = request.OnRelease;
    instance.OnLost = request.OnLost;
    instance.Depth = request.Depth;
    instance.Holder = request.Holder;
    instance.Anchor = request.Anchor;
    instance.Frame.Origin = request.Point;
    instance.Frame.Axis = request.Normal.SqrMagnitude() > 1.0e-12f ? request.Normal.Normalized() : Vec3d::Up();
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
    const bool relocated = placedBefore && serial == instance->AnchorSerial + 1 && serial == instance->RelocatedSerial
                        && instance->Space == ParticleSimulationSpace::World;
    instance->Frame = frame;
    if (relocated && instance->Path != ParticleStepPath::Relocated)
    {
        instance->Path = ParticleStepPath::Relocated;
        Relocating.push_back(effect);
    }
    else if (jumped)
        Jump(*instance);
    instance->AnchorSerial = serial;
    instance->PlacedIn = FrameSerial;
}

void ParticleRuntime::NoteRelocation(ParticleEffectHandle effect, std::uint32_t serial, const Transform3f& mapping)
{
    if (ParticleEffectInstance* instance = Instances.Find(effect))
    {
        instance->RelocatedSerial = serial;
        instance->Relocation = mapping;
    }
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

std::size_t ParticleRuntime::Release(const LeaseOwner& holder)
{
    // Transient requests, vfx.emit's and contact effects', hold no lease: none is theirs to let go.
    if (!holder.IsSet())
        return 0;
    const std::size_t queued = Requests.size();
    std::erase_if(Requests, [&](const ParticleSpawnRequest& request) { return request.Holder == holder; });
    std::size_t released = queued - Requests.size();
    Retiring.clear();
    Instances.ForEach([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
        if (instance.Kind == ParticleInstanceKind::Held && instance.Holder == holder)
            Retiring.push_back(handle);
    });
    for (const ParticleEffectHandle handle : Retiring)
        if (ParticleEffectInstance* instance = Instances.Find(handle))
        {
            EndNow(handle, *instance, instance->OnRelease);
            ++released;
        }
    Retiring.clear();
    return released;
}

bool ParticleRuntime::Holds(const LeaseOwner& holder, const ParticleSpawnRequest& request) const
{
    // A request's seed of zero picks one at the start, so it matches whichever was picked.
    const auto same = [&](DataAssetHandle effect, std::uint64_t seed, ParticleSimulationSpace space,
                          ParticleEndPolicy onRelease, ParticleEndPolicy onLost, const ParticleAnchor& anchor) {
        return effect == request.Effect && (request.Seed == 0 || seed == request.Seed) && space == request.Space
            && onRelease == request.OnRelease && onLost == request.OnLost && anchor.Entity == request.Anchor.Entity
            && anchor.Socket == request.Anchor.Socket && anchor.Offset == request.Anchor.Offset;
    };
    for (const ParticleSpawnRequest& queued : Requests)
        if (queued.Holder == holder
            && same(queued.Effect, queued.Seed, queued.Space, queued.OnRelease, queued.OnLost, queued.Anchor))
            return true;
    bool held = false;
    Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
        held = held
            || (instance.Kind == ParticleInstanceKind::Held && instance.Holder == holder
                && same(Effects[instance.EffectSlot].Asset, instance.Seed, instance.Space, instance.OnRelease,
                        instance.OnLost, instance.Anchor));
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
}

std::size_t ParticleRuntime::ActiveEmitters() const
{
    std::size_t active = 0;
    Instances.ForEach([&](ParticleEffectHandle, const ParticleEffectInstance& instance) {
        active += instance.EmitterCount + instance.LinkedCount;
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
            ResolveContactEffects(effects, slot);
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
                       return MayBeSeen(instance, viewer, environment.Wind);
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
                                const Vec3d& wind) const
{
    const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
    const bool local = instance.Space == ParticleSimulationSpace::Local;
    const bool jumps = local || instance.Fresh || instance.Activity == ParticleActivity::Paused;
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
        const ParticleEmitterState& state = instance.Emitters[emitter];
        const float travel = ParticleTravelBound(definition, wind);
        const Aabb3d drawn = ParticleDrawnBounds(definition, state, local ? &instance.Frame : nullptr);
        if (drawn.IsValid() && viewer.View.IntersectsAabb(Grown(drawn, travel)))
            return true;
        if (instance.Emission != ParticleEmission::Playing || EmissionDone(definition, state, instance))
            continue;
        // A moving emitter's velocity reaches its particles: there is no bound on where they go.
        if (!local && definition.InheritVelocity > 0.0f)
            return true;
        Aabb3d spawns = Aabb3d::Empty();
        spawns.ExpandToInclude(instance.Frame.Origin);
        spawns.ExpandToInclude(jumps ? instance.Frame.Origin : instance.StepFrom);
        if (viewer.View.IntersectsAabb(Grown(spawns, travel + definition.MaxReach)))
            return true;
    }
    for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
    {
        const ParticleLinkedState& state = instance.Linked[linked];
        const ParticleEmitterDefinition& definition = effect.Emitters[state.Emitter];
        const Aabb3d drawn = ParticleDrawnBounds(definition, state.State, nullptr);
        if (drawn.IsValid() && viewer.View.IntersectsAabb(Grown(drawn, ParticleTravelBound(definition, wind))))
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
    ResolveContactEffects(effects, slot);
    EffectsByAsset.emplace(asset.ToToken(), index);
    return index;
}

void ParticleRuntime::ResolveContactEffects(DataAssetCache& effects, EffectSlot& slot) const
{
    slot.ContactEffects.fill({});
    const std::size_t emitters = std::min(slot.Effect->Emitters.size(), kMaxParticleEmitters);
    for (std::size_t emitter = 0; emitter < emitters; ++emitter)
    {
        const std::string& path = slot.Effect->Emitters[emitter].Collision.ContactEffect;
        if (path.empty())
            continue;
        const DataAssetHandle handle = effects.Find(path);
        const ParticleEffect* played = effects.TryGet<ParticleEffect>(handle, kParticleEffectType);
        // A contact effect ends by itself, as anything vfx.emit plays must.
        if (played != nullptr && !played->Endless)
            slot.ContactEffects[emitter] = handle;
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
    return static_cast<std::uint32_t>(std::min<std::size_t>(Settings.MaxContactEffects, Bounds.Effects - reserved - used));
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
    const auto forEachMover = [&](auto&& visit) {
        Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
            if (instance.Activity != ParticleActivity::Stepping)
                return;
            const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
            const auto consider = [&](std::uint32_t emitter, ParticleEmitterState& state) {
                const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
                if (state.Count > 0 && !Collides(instance, definition, environment) && !(links && state.MeetsAperture))
                    visit(instance, definition, emitter, state);
            };
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                consider(emitter, instance.Emitters[emitter]);
            for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
                consider(instance.Linked[linked].Emitter, instance.Linked[linked].State);
        });
    };
    std::uint32_t wanderers = 0;
    forEachMover([&](const ParticleEffectInstance&, const ParticleEmitterDefinition& definition, std::uint32_t,
                     const ParticleEmitterState& state) {
        if (definition.Turbulence > 0.0f)
            wanderers += state.Count;
    });
    if (wanderers < kParallelWanderers)
        return;
    const std::uint32_t blocksPerJob = std::max<std::uint32_t>(kParticlesPerMoveJob / Pool.BlockSize(), 1);
    forEachMover([&](ParticleEffectInstance& instance, const ParticleEmitterDefinition&, std::uint32_t emitter,
                     ParticleEmitterState& state) {
        const auto moved = static_cast<std::uint32_t>(Moved.size());
        Moved.push_back({ .State = &state, .Bounds = {} });
        std::uint32_t block = state.Head;
        for (std::uint32_t remaining = state.Count; remaining > 0;)
        {
            const std::uint32_t count = std::min(remaining, blocksPerJob * Pool.BlockSize());
            MoveRanges.push_back({ .Instance = &instance,
                                   .State = &state,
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
        EmitterContacts none;
        range.Bounds = EmitterStep(Pool, untouchedStats, untouchedLive,
                                   Effects[instance.EffectSlot].Effect->Emitters[range.Emitter], *range.State,
                                   instance.Seed, range.Emitter, MotionOf(instance, elapsed, environment.Wind), none)
                           .MoveFrom(static_cast<float>(instance.Fresh ? 0.0 : seconds), range.Block, range.Count);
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

void ParticleRuntime::Step(ParticleEffectInstance& instance, double seconds, double elapsed,
                           const ParticleEnvironment& environment)
{
    const EffectSlot& slot = Effects[instance.EffectSlot];
    const ParticleEffect& effect = *slot.Effect;
    const double step = instance.Fresh ? 0.0 : seconds;
    const EmitterMotion motion = MotionOf(instance, elapsed, environment.Wind);
    const bool emitting = instance.Emission == ParticleEmission::Playing && IsPresented(instance);
    const bool transient = instance.Kind == ParticleInstanceKind::Transient;
    const auto stepStates = [&](InstanceLinks* links) {
        // A state is given particles by the states stepped before it, and moves only those it held before.
        std::array<std::uint32_t, InstanceLinks::kStates> held;
        if (links)
        {
            held.fill(0);
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                held[emitter] = instance.Emitters[emitter].Count;
            for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
                held[kMaxParticleEmitters + linked] = instance.Linked[linked].State.Count;
        }

        const auto stepState = [&](std::uint32_t state, std::uint32_t emitter, ParticleEmitterState& states, bool home) {
            const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
            const std::uint32_t holding = links ? held[state] : states.Count;
            const bool collides = Collides(instance, definition, environment);
            EmitterContacts contacts;
            if (collides)
            {
                // Particles that arrived since the rays were planned hold none of them.
                RaysHeld -= RaysHeldFor(instance, definition, states, home, holding);
                contacts = { .Queries = environment.Collision,
                             .Filter = { .IncludeTriggers = false, .IncludeCharacters = definition.Collision.HitsCharacters },
                             .Rays = RaysLeft - std::min(RaysLeft, RaysHeld),
                             .Effect = slot.ContactEffects[emitter],
                             .EffectUnresolved = !definition.Collision.ContactEffect.empty()
                                              && !slot.ContactEffects[emitter].IsValid(),
                             .EffectDepth = static_cast<std::uint8_t>(instance.Depth + 1),
                             .InstanceSeed = instance.Seed,
                             .Requests = &Requests,
                             .RequestLimit = Bounds.SpawnRequests,
                             .EffectsLeft = &ContactEffectsLeft };
                if (definition.Collision.MaxRays > 0)
                    contacts.Rays = std::min(contacts.Rays, definition.Collision.MaxRays);
            }
            const ParticleMovedBounds* movedAhead = nullptr;
            if (NextMoved < Moved.size() && Moved[NextMoved].State == &states)
                movedAhead = &Moved[NextMoved++].Bounds;
            const auto began = collides ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            EmitterStep stepper(Pool, Stats, Live, definition, states, instance.Seed, emitter, motion, contacts);
            if (links)
            {
                std::uint32_t nearSide = kNoState;
                if (home && motion.Passage != nullptr)
                    if (const std::uint32_t found =
                            FindLinked(instance, emitter, motion.Passage->Link, OtherSide(motion.Passage->Entered));
                        found != kNoState)
                        nearSide = kMaxParticleEmitters + found;
                stepper.PassLinks(*links, state, nearSide);
            }
            stepper.Run(step, home && emitting && !(definition.Endless && transient), instance.EmissionScale, movedAhead,
                        holding);
            if (!collides)
                return;
            RaysLeft -= contacts.Cast;
            Stats.CollideMilliseconds +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        };
        // The emitters' own states, then the linked states, those crossings make as the step goes included.
        for (std::uint32_t index = 0; index < instance.EmitterCount + instance.LinkedCount; ++index)
        {
            const bool home = index < instance.EmitterCount;
            ParticleLinkedState* linked = home ? nullptr : &instance.Linked[index - instance.EmitterCount];
            stepState(home ? index : kMaxParticleEmitters + (index - instance.EmitterCount),
                      home ? index : linked->Emitter, home ? instance.Emitters[index] : linked->State, home);
        }
    };
    if (!environment.Links.empty() && instance.Space == ParticleSimulationSpace::World)
    {
        InstanceLinks links(environment.Links, environment.LocalCollision, instance, Pool);
        stepStates(&links);
    }
    else
        stepStates(nullptr);

    // A linked state retires with its last particle; the rest keep their order.
    std::uint32_t kept = 0;
    for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
        if (instance.Linked[linked].State.Count > 0)
            instance.Linked[kept++] = instance.Linked[linked];
    instance.LinkedCount = kept;
    instance.StepFrom = instance.Frame.Origin;
    instance.Path = ParticleStepPath::Straight;
    instance.Fresh = false;
}

void ParticleRuntime::ResolveRelocations(std::span<const ResolvedLink> links)
{
    for (const ParticleEffectHandle handle : Relocating)
    {
        ParticleEffectInstance* found = Instances.Find(handle);
        if (found == nullptr || found->Path != ParticleStepPath::Relocated)
            continue;
        ParticleEffectInstance& instance = *found;
        instance.Path = ParticleStepPath::Straight;
        // A paused instance lays no path, as across any jump.
        if (instance.Activity != ParticleActivity::Stepping || links.empty())
        {
            Jump(instance);
            continue;
        }
        // Where the anchor would be had it not been carried: the straight path from
        // where it was to there passes the aperture it entered.
        const Vec3d uncarried = InverseRigidMapping(instance.Relocation).TransformPoint(instance.Frame.Origin);
        const std::optional<LinkContinuation> through =
            ContinueThroughLinks(links, instance.StepFrom, uncarried, LinkEntry::Sight);
        if (!through || (through->End - instance.Frame.Origin).SqrMagnitude() > kAnchorLandingMetres * kAnchorLandingMetres)
        {
            Jump(instance);
            continue;
        }
        if (!Rehome(instance, through->Link->Id, through->Entered))
        {
            ++Stats.RefusedCrossings;
            Jump(instance);
            continue;
        }
        instance.Path = ParticleStepPath::ThroughLink;
        instance.Passage = { .Link = through->Link->Id,
                             .Entered = through->Entered,
                             .Entry = through->Crossing.Point,
                             .Exit = through->Exit,
                             .Back = through->Mapping.Rotation.Conjugate() };
    }
    Relocating.clear();
}

bool ParticleRuntime::Rehome(ParticleEffectInstance& instance, LinkId link, DockSide entered)
{
    const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
    // An emitter needs a state on the near side for what it holds and for what it may still spawn there.
    const auto needsNearSide = [&](std::uint32_t emitter) {
        return instance.Emitters[emitter].Count > 0
            || (instance.Emission == ParticleEmission::Playing
                && !EmissionDone(effect.Emitters[emitter], instance.Emitters[emitter], instance));
    };
    std::uint32_t made = 0;
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (needsNearSide(emitter) && FindLinked(instance, emitter, link, entered) == kNoState)
            ++made;
    if (instance.LinkedCount + made > kMaxLinkedParticleStates)
        return false;
    // The far side's particles become the emitter's own, and its own those of the side it left.
    const DockSide back = OtherSide(entered);
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        std::uint32_t linked = FindLinked(instance, emitter, link, entered);
        if (linked == kNoState)
        {
            if (!needsNearSide(emitter))
                continue;
            linked = instance.LinkedCount++;
            instance.Linked[linked] = ParticleLinkedState{ .Link = link, .Entered = back, .Emitter = emitter, .State = {} };
        }
        else
            instance.Linked[linked].Entered = back;
        SwapChains(instance.Emitters[emitter], instance.Linked[linked].State);
        instance.Emitters[emitter].StripBroken = true;
    }
    return true;
}

void ParticleRuntime::FindApertures(const ParticleEnvironment& environment, double seconds, double elapsed)
{
    const std::span<const ResolvedLink> links = environment.Links;
    if (links.empty())
        return;
    Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
        if (instance.Activity != ParticleActivity::Stepping || instance.Space != ParticleSimulationSpace::World)
            return;
        const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
        const float step = instance.Fresh ? 0.0f : static_cast<float>(seconds);
        const EmitterMotion motion = MotionOf(instance, elapsed, environment.Wind);
        const bool emits = instance.Emission == ParticleEmission::Playing && IsPresented(instance);
        const auto mark = [&](const ParticleEmitterDefinition& definition, ParticleEmitterState& state, bool spawns) {
            Aabb3d reached = state.Count > 0 ? state.Bounds : Aabb3d::Empty();
            float fastest = state.FastestSquared;
            if (spawns)
            {
                Aabb3d path = Aabb3d::Empty();
                path.ExpandToInclude(motion.From);
                path.ExpandToInclude(motion.To);
                if (motion.Passage != nullptr)
                {
                    path.ExpandToInclude(motion.Passage->Entry);
                    path.ExpandToInclude(motion.Passage->Exit);
                }
                reached = reached.ExpandedToInclude(Grown(path, definition.Shape == ParticleSpawnShape::Sphere ? definition.Radius : 0.0f));
                fastest = std::max(fastest, FastestSpawnSquared(definition, motion));
            }
            state.MeetsAperture = false;
            if (!reached.IsValid())
                return;
            const Aabb3d swept = Grown(reached, ParticleStepReach(definition, std::sqrt(fastest), environment.Wind, step)
                                                    + definition.MaxReach);
            for (const ResolvedLink& link : links)
                for (const DockSide side : { DockSide::A, DockSide::B })
                    if (Enters(LinkEntry::Shown, link, side)
                        && BoxStraddlesAperture(side == DockSide::A ? link.FrameA : link.FrameB, swept))
                    {
                        state.MeetsAperture = true;
                        return;
                    }
        };
        for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        {
            const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
            mark(definition, instance.Emitters[emitter],
                 emits && !EmissionDone(definition, instance.Emitters[emitter], instance));
        }
        for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
            mark(effect.Emitters[instance.Linked[linked].Emitter], instance.Linked[linked].State, false);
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
    for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
        free(instance.Linked[linked].State);
    instance.LinkedCount = 0;
}

bool ParticleRuntime::Retires(const ParticleEffectInstance& instance) const
{
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (instance.Emitters[emitter].Count > 0)
            return false;
    for (std::uint32_t linked = 0; linked < instance.LinkedCount; ++linked)
        if (instance.Linked[linked].State.Count > 0)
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
