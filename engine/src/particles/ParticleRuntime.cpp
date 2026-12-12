#include <particles/ParticleRuntime.h>

#include <assets/data/DataAssetCache.h>
#include <core/hash/SplitMix64.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleSampling.h>
#include <jobs/JobSystem.h>
#include <physics/PhysicsQueries.h>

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
    if (!instance.Fresh && elapsed > 0.0)
        motion.Velocity = (motion.To - motion.From) * static_cast<float>(1.0 / elapsed);
    return motion;
}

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

    // `movedAhead` holds what workers already moved its particles to this
    // update, or is null when the step moves them itself.
    void Run(double seconds, bool emitting, double emissionScale, const ParticleMovedBounds* movedAhead)
    {
        StepSeconds = seconds;
        EmissionScale = emissionScale;
        if (movedAhead != nullptr)
        {
            Lowest = movedAhead->Lowest;
            Highest = movedAhead->Highest;
        }
        else
            MoveFrom(static_cast<float>(seconds), State.Head, State.Count);
        if (Definition.Render == ParticleRenderMode::Ribbon)
            ExpireInOrder();
        else
            Expire();
        if (emitting)
            Emit(seconds);
        State.Bounds = Lowest.X <= Highest.X ? Aabb3d(Lowest, Highest) : Aabb3d::Empty();
    }

    // Moves `count` particles from the start of `block` on, and grows only
    // its own bounds: what moving touches is those particles alone.
    ParticleMovedBounds MoveFrom(float seconds, std::uint32_t block, std::uint32_t count)
    {
        if (Contacts.Queries == nullptr && Definition.Turbulence <= 0.0f)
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
    // its path for surfaces, and leave alone what has come to rest.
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
                Columns.Age[p] = age + seconds;
                if (Columns.RestAge[p] != kParticleMoving)
                {
                    Include(from);
                    continue;
                }
                const Vec3d start(Columns.VelocityX[p], Columns.VelocityY[p], Columns.VelocityZ[p]);
                Vec3d to = from + start * motion.VelocityGain + Acceleration * motion.AccelerationGain;
                Vec3d velocity = start * motion.Decay + Acceleration * motion.VelocityGain;
                if (turbulent)
                    to += ParticleTurbulenceBetween(Definition, Columns.Seed[p], age, age + seconds);
                if (Contacts.Queries != nullptr)
                {
                    const float radius = ContactRadius(Columns.Seed[p], (age + seconds) * Columns.InverseLifetime[p]);
                    const ContactOutcome outcome = Sweep(Columns.Seed[p], radius, from, to, velocity);
                    if (outcome == ContactOutcome::Destroyed)
                    {
                        Columns.Age[p] = kRemovedAge;
                        continue;
                    }
                    // It came to rest somewhere inside the step; the step's end is close enough.
                    if (outcome == ContactOutcome::Resting)
                        Columns.RestAge[p] = age + seconds;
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
    ContactOutcome Sweep(std::uint32_t seed, float radius, Vec3d from, Vec3d& to, Vec3d& velocity)
    {
        const ParticleCollisionDefinition& collision = Definition.Collision;
        for (std::uint32_t bounce = 0;; ++bounce)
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
            if (Contacts.Cast == Contacts.Rays)
            {
                ++Stats.RaysRefused;
                if (collision.OutOfRays == ParticleRayShortfall::Skip)
                    return ContactOutcome::Moving;
                ++Stats.DestroyedOutOfRays;
                return ContactOutcome::Destroyed;
            }
            ++Contacts.Cast;
            ++Stats.RaysCast;
            const Vec3d direction = path * (1.0f / length);
            const RaycastHit hit = Contacts.Queries->Raycast(from, direction, length + radius, Contacts.Filter);
            // A ray leaving a surface, as one starting inside a solid does, is no contact.
            if (!hit.Hit || path.Dot(hit.Normal) >= 0.0f)
                return ContactOutcome::Moving;
            ++Stats.Collisions;
            const Vec3d normal = hit.Normal;
            // Where the centre is when its surface touches the struck surface's
            // plane, or where it starts if it is nearer than its radius already.
            const float facing = -direction.Dot(normal);
            const float reached = std::max(hit.Distance - radius / facing, 0.0f);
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
            const std::size_t last = Pool.First(State.Tail) + (State.Count - 1) % BlockSize;
            if (last != index)
                Pool.Move(last, index);
            --State.Count;
            --Live;
            ++Stats.Expired;
            if (State.Count % BlockSize == 0)
                PopTail();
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
                --Live;
                ++Stats.Expired;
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
            PopTail();
    }

    [[nodiscard]] std::uint32_t BlocksFor(std::uint32_t particles) const
    {
        return (particles + BlockSize - 1) / BlockSize;
    }

    void PopTail()
    {
        const std::uint32_t emptied = State.Tail;
        State.Tail = Pool.PreviousOf(emptied);
        if (State.Tail == kNoParticleBlock)
            State.Head = kNoParticleBlock;
        else
            Pool.NextOf(State.Tail) = kNoParticleBlock;
        Pool.Release(emptied);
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
        const double distance = static_cast<double>((Motion.To - Motion.From).Magnitude());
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
        const ParticleSpawnSample sample = SampleParticleSpawn(Definition, Motion.Axis, seed);
        const float inverseLifetime = 1.0f / sample.Lifetime;
        if (age * inverseLifetime >= 1.0f)
        {
            ++Stats.Spawned;
            ++Stats.Expired;
            return;
        }
        if (State.Count % BlockSize == 0 && Pool.FreeBlocks() == 0)
        {
            ++Stats.RefusedParticles;
            return;
        }
        ++Stats.Spawned;
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, age);
        const Vec3d a = Acceleration;
        const Vec3d start = sample.Velocity + Motion.Velocity * Definition.InheritVelocity;
        const Vec3d origin = PointAlong(Motion.From, Motion.To, StepSeconds > 0.0 ? 1.0 - spawnAge / StepSeconds : 1.0);
        const Vec3d spawned = origin + sample.Offset;
        Vec3d position = spawned + start * motion.VelocityGain + a * motion.AccelerationGain;
        Vec3d velocity = start * motion.Decay + a * motion.VelocityGain;
        if (Definition.Turbulence > 0.0f)
            position += ParticleTurbulenceBetween(Definition, seed, 0.0f, age);
        ContactOutcome outcome = ContactOutcome::Moving;
        if (Contacts.Queries != nullptr)
            outcome = Sweep(seed, ContactRadius(seed, age * inverseLifetime), spawned, position, velocity);
        if (outcome == ContactOutcome::Destroyed)
        {
            ++Stats.Expired;
            return;
        }
        if (State.Count % BlockSize == 0)
            (void)GrowTail();
        const std::size_t index = Pool.First(State.Tail) + State.Count % BlockSize;
        Columns.PositionX[index] = position.X;
        Columns.PositionY[index] = position.Y;
        Columns.PositionZ[index] = position.Z;
        Columns.VelocityX[index] = velocity.X;
        Columns.VelocityY[index] = velocity.Y;
        Columns.VelocityZ[index] = velocity.Z;
        Columns.Age[index] = age;
        Columns.InverseLifetime[index] = inverseLifetime;
        Columns.RestAge[index] = outcome == ContactOutcome::Resting ? age : kParticleMoving;
        Columns.Seed[index] = seed;
        Columns.StartsStrip[index] = State.StripBroken ? 1 : 0;
        State.StripBroken = false;
        ++State.Count;
        ++Live;
        Include(position);
    }

    bool GrowTail()
    {
        const std::uint32_t block = Pool.Acquire();
        if (block == kNoParticleBlock)
            return false;
        Pool.PreviousOf(block) = State.Tail;
        if (State.Tail == kNoParticleBlock)
            State.Head = block;
        else
            Pool.NextOf(State.Tail) = block;
        State.Tail = block;
        return true;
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
    instance->Frame = frame;
    if (jumped)
        Jump(*instance);
    instance->AnchorSerial = serial;
    instance->PlacedIn = FrameSerial;
}

void ParticleRuntime::Jump(ParticleEffectInstance& instance)
{
    instance.StepFrom = instance.Frame.Origin;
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
        active += instance.EmitterCount;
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
    ForEachCollidingEmitter([&](const ParticleEffectInstance&, std::uint32_t) { ++colliding; });
    if (colliding == 0)
        return;
    RayShare = RaysLeft / colliding;
    ForEachCollidingEmitter([&](const ParticleEffectInstance& instance, std::uint32_t emitter) {
        RaysHeld += RaysHeldFor(instance, emitter);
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

std::uint32_t ParticleRuntime::RaysHeldFor(const ParticleEffectInstance& instance, std::uint32_t emitter) const
{
    const ParticleEmitterDefinition& definition = Effects[instance.EffectSlot].Effect->Emitters[emitter];
    const ParticleEmitterState& state = instance.Emitters[emitter];
    // At most what it could need: every particle it may hold while it still emits,
    // the ones it holds once it has finished.
    const bool emitting = instance.Emission == ParticleEmission::Playing && IsPresented(instance)
                       && !EmissionDone(definition, state, instance);
    std::uint32_t held = std::min(RayShare, emitting ? definition.MaxParticles : state.Count);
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
    // Every emitter that moves without colliding, a visit each, in the order the steps take them.
    const auto forEachMover = [&](auto&& visit) {
        Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
            if (instance.Activity != ParticleActivity::Stepping)
                return;
            const ParticleEffect& effect = *Effects[instance.EffectSlot].Effect;
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                if (instance.Emitters[emitter].Count > 0 && !Collides(instance, effect.Emitters[emitter], environment))
                    visit(instance, effect.Emitters[emitter], emitter);
        });
    };
    std::uint32_t wanderers = 0;
    forEachMover([&](const ParticleEffectInstance& instance, const ParticleEmitterDefinition& definition, std::uint32_t emitter) {
        if (definition.Turbulence > 0.0f)
            wanderers += instance.Emitters[emitter].Count;
    });
    if (wanderers < kParallelWanderers)
        return;
    const std::uint32_t blocksPerJob = std::max<std::uint32_t>(kParticlesPerMoveJob / Pool.BlockSize(), 1);
    forEachMover([&](ParticleEffectInstance& instance, const ParticleEmitterDefinition&, std::uint32_t emitter) {
        const ParticleEmitterState& state = instance.Emitters[emitter];
        const auto moved = static_cast<std::uint32_t>(Moved.size());
        Moved.push_back({ .State = &state, .Bounds = {} });
        std::uint32_t block = state.Head;
        for (std::uint32_t remaining = state.Count; remaining > 0;)
        {
            const std::uint32_t count = std::min(remaining, blocksPerJob * Pool.BlockSize());
            MoveRanges.push_back(
                { .Instance = &instance, .Emitter = emitter, .Block = block, .Count = count, .Moved = moved, .Bounds = {} });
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
                                   Effects[instance.EffectSlot].Effect->Emitters[range.Emitter],
                                   instance.Emitters[range.Emitter], instance.Seed, range.Emitter,
                                   MotionOf(instance, elapsed, environment.Wind), none)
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
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
        const bool collides = Collides(instance, definition, environment);
        EmitterContacts contacts;
        if (collides)
        {
            RaysHeld -= RaysHeldFor(instance, emitter);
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
        if (NextMoved < Moved.size() && Moved[NextMoved].State == &instance.Emitters[emitter])
            movedAhead = &Moved[NextMoved++].Bounds;
        const auto began = collides ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        EmitterStep(Pool, Stats, Live, definition, instance.Emitters[emitter], instance.Seed, emitter, motion, contacts)
            .Run(step, emitting && !(definition.Endless && transient), instance.EmissionScale, movedAhead);
        if (!collides)
            continue;
        RaysLeft -= contacts.Cast;
        Stats.CollideMilliseconds +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    }
    instance.StepFrom = instance.Frame.Origin;
    instance.Fresh = false;
}

void ParticleRuntime::FreeParticles(ParticleEffectInstance& instance)
{
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
    {
        ParticleEmitterState& state = instance.Emitters[emitter];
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
    }
}

bool ParticleRuntime::Retires(const ParticleEffectInstance& instance) const
{
    for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
        if (instance.Emitters[emitter].Count > 0)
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
