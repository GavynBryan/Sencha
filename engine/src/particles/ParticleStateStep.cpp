#include "ParticleStateStep.h"

#include <core/hash/SplitMix64.h>
#include <particles/ParticleBounds.h>
#include <particles/ParticleMotion.h>
#include <particles/ParticleSampling.h>
#include <physics/LinkedPhysicsQueries.h>
#include <zone/CrossingAdmission.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <type_traits>

namespace
{
// A rate owing 36.9999999999 particles after summing many steps owes 37.
constexpr double kOwedRounding = 1.0e-9;

// A path shorter than this, in metres, casts no ray.
constexpr float kShortestSweptPath = 1.0e-5f;

// Expiry removes a particle whose age is this, whatever its lifetime.
constexpr float kRemovedAge = std::numeric_limits<float>::max();

// As kRemovedAge, for a particle that went on in another state: it did not expire.
constexpr float kCrossedAge = std::numeric_limits<float>::infinity();

inline Vec3d PointAlong(const Vec3d& from, const Vec3d& to, double fraction)
{
    const float f = static_cast<float>(std::clamp(fraction, 0.0, 1.0));
    return from + (to - from) * f;
}

enum class ContactOutcome : std::uint8_t
{
    Moving,
    Resting,
    Destroyed,
};

template <bool kLinking>
float PathLength(const ParticleStepMotion& motion)
{
    if constexpr (kLinking)
        if (motion.Passage != nullptr)
            return (motion.Passage->Entry - motion.From).Magnitude() + (motion.To - motion.Passage->Exit).Magnitude();
    return (motion.To - motion.From).Magnitude();
}

// Where the emitter was `fraction` of the way along its path, and whether that is before the link it passed.
struct PathPoint
{
    Vec3d Origin = Vec3d::Zero();
    bool NearSide = false;
};

PathPoint PointOnPath(const ParticleStepMotion& motion, double fraction)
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
inline bool Append(ParticleBlockPool& pool, const ParticleColumns& columns, ParticleEmitterState& state,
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

// Where a particle crossing a link in its step goes on: the slot, and the link
// whose exit it continues from.
struct ParticlePassing
{
    std::uint32_t From = kNoStateSlot;
    std::uint32_t To = kNoStateSlot;
    const ResolvedLink* Link = nullptr;
    DockSide Entered = DockSide::A;
};

struct ParticleFlight
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
};

// How the particles of one state fall: which way, and all that pulls on them, in the space they are stored in.
struct ParticleFall
{
    ::GravityFrame GravityFrame{};
    Vec3d Acceleration = Vec3d::Zero();
};

// Advances one emitter: moves its particles, retires the expired, and spawns what
// its bursts, rate and distance owe over the step, each new particle where the
// emitter was at its spawn instant and aged by the rest of the step. Only a
// `kLinking` step, of a world-space instance while links are active, passes them.
template <bool kLinking>
class EmitterStep
{
public:
    explicit EmitterStep(const ParticleStateStep& step)
        : Pool(step.Pool)
        , Stats(step.Stats)
        , Live(step.Live)
        , Definition(step.Definition)
        , State(step.State)
        , EffectSeed(step.EffectSeed)
        , Scale(step.Scale)
        , Emitter(step.Emitter)
        , Motion(step.Motion)
        , Contacts(step.Contacts)
        , StateFall(FallBy(step.GravityFrame))
        , Columns(step.Pool.Columns())
        , BlockSize(step.Pool.BlockSize())
    {
    }

    // The links its particles may pass, as the state in `slot`; `nearSide`, when
    // set, the slot its spawns before the link its emitter passed go to.
    void PassLinks(ParticleInstanceLinks& links, std::uint32_t slot, std::uint32_t nearSide)
        requires kLinking
    {
        Links = &links;
        Slot = slot;
        NearSide = nearSide;
        Crosses = State.MeetsAperture;
    }

    void Run(const ParticleStateRun& run)
    {
        const double seconds = run.Seconds;
        const bool emitting = run.Emitting;
        StepSeconds = seconds;
        EmissionScale = run.EmissionScale;
        if (run.MovedAhead != nullptr)
        {
            Lowest = run.MovedAhead->Lowest;
            Highest = run.MovedAhead->Highest;
        }
        else
            MoveFrom(static_cast<float>(seconds), State.Head, run.Moving);
        if (Definition.Render == ParticleRenderMode::Ribbon)
            ExpireInOrder();
        else
            Expire();
        if (emitting)
            Emit(seconds);
        State.Bounds = Lowest.X <= Highest.X ? Aabb3d(Lowest, Highest) : Aabb3d::Empty();
        if constexpr (kLinking)
        {
            State.Bounds = State.Bounds.ExpandedToInclude(Links->Stepping(Slot));
            State.FastestSquared = State.Count == 0 ? 0.0f
                                 : emitting ? std::max(State.FastestSquared, FastestSpawnSquared(Definition, Motion))
                                            : State.FastestSquared;
        }
    }

    // Moves `count` particles from the start of `block` on, and grows only
    // its own bounds: what moving touches is those particles alone.
    ParticleMovedBounds MoveFrom(float seconds, std::uint32_t block, std::uint32_t count)
    {
        if (Contacts.Queries == nullptr && Definition.Turbulence <= 0.0f && !(kLinking && Crosses))
            Move(seconds, block, count);
        else
            MoveEach(seconds, block, count);
        return { Lowest, Highest };
    }

private:
    [[nodiscard]] ParticleFall FallBy(const GravityFrame& frame) const
    {
        const Gravity gravity = GravityIn(Motion.WorldGravity, frame);
        return { frame, Motion.ToStored ? ParticlePullTurned(Definition, gravity, Motion.Wind, *Motion.ToStored)
                                        : ParticlePullOf(ParticleAccelerationUnder(Definition, gravity), Motion.Wind,
                                                         Definition.Drag * Definition.WindResponse) };
    }

    // Move and MoveEach fuse their multiply-adds by hand, so a particle's bits do not depend on
    // which caller inlines them (docs/particles/runtime.md, "Workers").
    void Move(float seconds, std::uint32_t firstBlock, std::uint32_t remaining)
    {
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, seconds);
        const Vec3d drift = StateFall.Acceleration * motion.AccelerationGain;
        const Vec3d pull = StateFall.Acceleration * motion.VelocityGain;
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
                px[i] += std::fma(x0, motion.VelocityGain, drift.X);
                py[i] += std::fma(y0, motion.VelocityGain, drift.Y);
                pz[i] += std::fma(z0, motion.VelocityGain, drift.Z);
                vx[i] = std::fma(x0, motion.Decay, pull.X);
                vy[i] = std::fma(y0, motion.Decay, pull.Y);
                vz[i] = std::fma(z0, motion.Decay, pull.Z);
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
        const Vec3d drift = StateFall.Acceleration * motion.AccelerationGain;
        const Vec3d pull = StateFall.Acceleration * motion.VelocityGain;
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
                Vec3d to = ParticleScaledSum(from, start, motion.VelocityGain) + drift;
                Vec3d velocity = ParticleScaledSum(pull, start, motion.Decay);
                if (turbulent)
                    to += ParticleTurbulenceBetween(Definition, seed, age, endAge);
                [[maybe_unused]] ParticlePassing passing{ .From = Slot };
                ContactOutcome outcome = ContactOutcome::Moving;
                if constexpr (kLinking)
                {
                    // One that expires in this step goes nowhere.
                    ParticlePassing* passes =
                        Crosses && endAge * Columns.InverseLifetime[p] < 1.0f ? &passing : nullptr;
                    if (Contacts.Queries != nullptr)
                        outcome = Sweep(seed, ContactRadius(seed, endAge * Columns.InverseLifetime[p]), StateFall,
                                        from, to, velocity, passes);
                    else if (passes != nullptr)
                        outcome = FlyThrough(seed, age, seconds, StateFall.Acceleration, from, start, to, velocity,
                                             passing);
                }
                else if (Contacts.Queries != nullptr)
                    outcome = Sweep(seed, ContactRadius(seed, endAge * Columns.InverseLifetime[p]), StateFall, from,
                                    to, velocity, nullptr);
                if (outcome == ContactOutcome::Destroyed)
                {
                    Columns.Age[p] = kRemovedAge;
                    continue;
                }
                // It came to rest somewhere inside the step; the step's end is close enough.
                if (outcome == ContactOutcome::Resting)
                    Columns.RestAge[p] = endAge;
                if (kLinking && passing.To != kNoStateSlot)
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
        if (Definition.Render == ParticleRenderMode::Billboard && Definition.Facing == ParticleFacing::Flat
            && Definition.FacingAxis == ParticleFacingAxis::Up)
            return 0.0f;
        return Scale * ParticleHalfSize(Definition, seed, life);
    }

    // Of what is given off beside the emitter, or on the near side of the link it passed this step.
    [[nodiscard]] ParticleFall FallWhereSpawned(bool nearSide) const
    {
        return nearSide ? FallBy(Links->StateGravityFrame(NearSide)) : StateFall;
    }

    // Moves `to` and `velocity` to where the path's contacts leave them, a bounce at a
    // time, its surface `radius` from its centre (docs/particles/runtime.md, "Collision").
    // With `passing`, the path goes on through the first link it reaches before a
    // contact, and its rest is swept from the other aperture, falling as it does there.
    ContactOutcome Sweep(std::uint32_t seed, float radius, ParticleFall fall, Vec3d from, Vec3d& to, Vec3d& velocity,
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
            if (Contacts.Cast == Contacts.Rays)
            {
                ++Stats.RaysRefused;
                if (collision.OutOfRays == ParticleRayShortfall::Skip)
                {
                    const std::optional<LinkContinuation> through = AheadOnPath(from, to, passing);
                    return through && !Carry(*through->Link, through->Entered, through->Mapping, through->Exit, from,
                                             to, velocity, *passing)
                             ? ContactOutcome::Destroyed
                             : ContactOutcome::Moving;
                }
                ++Stats.DestroyedOutOfRays;
                return ContactOutcome::Destroyed;
            }
            ++Contacts.Cast;
            ++Stats.RaysCast;
            const Vec3d direction = path * (1.0f / length);
            const LinkedRaycastHit traced = Cast(from, direction, length + radius, passing);
            // The ray's own passage is the decision: it reaches the aperture first, or a contact
            // stands in front of it. What lies past an aperture is met from the exit once crossed.
            if (const std::optional<LinkPassage>& crossing = traced.Through)
            {
                if (passing != nullptr && passing->To == kNoStateSlot && crossing->Distance <= length)
                {
                    if (!Carry(Links->Find(crossing->Id), crossing->Entered, crossing->Mapping, crossing->Exit, from, to,
                               velocity, *passing))
                        return ContactOutcome::Destroyed;
                    fall = FallBy(Links->StateGravityFrame(passing->To));
                    continue;
                }
                return ContactOutcome::Moving;
            }
            const RaycastHit& hit = traced.Hit;
            // A ray leaving a surface, as one starting inside a solid does, is no contact.
            const bool meets = hit.Hit && path.Dot(hit.Normal) < 0.0f;
            if (!meets)
                return ContactOutcome::Moving;
            const Vec3d normal = hit.Normal;
            // Where the centre is when its surface touches the struck surface's
            // plane, or where it starts if it is nearer than its radius already.
            const float facing = -direction.Dot(normal);
            const float reached = std::max(hit.Distance - radius / facing, 0.0f);
            ++Stats.Collisions;
            ++bounce;
            const float clearance = (hit.Distance - reached) * facing;
            const Vec3d struck = from + direction * reached;
            const Vec3d surface = struck + normal * (kParticleContactSeparation - clearance);
            const Vec3d contact = struck + normal * (std::max(radius - clearance, 0.0f) + kParticleContactSeparation);
            const float inward = -velocity.Dot(normal);
            const float settling = kParticleRestSpeed + std::abs(fall.Acceleration.Dot(normal)) * static_cast<float>(StepSeconds);
            if (collision.Response != ParticleContactResponse::Bounce || inward > settling)
                AnswerContact(seed, surface, normal, hit.Entity, fall.GravityFrame);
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

    // On from the exit of the link a particle passed this step, or, near an aperture, up to
    // it, with the passage the path makes (docs/particles/runtime.md, "Collision at an aperture").
    [[nodiscard]] LinkedRaycastHit Cast(const Vec3d& from, const Vec3d& direction, float length,
                                        const ParticlePassing* passing) const
    {
        if constexpr (kLinking)
        {
            if (passing != nullptr && passing->Link != nullptr)
                return RaycastFromLinkExit(*Contacts.Queries, Links->Links, *passing->Link, passing->Entered,
                                           Links->Sets, from, direction, length, Contacts.Filter, kParticleLinkEntry);
            if (Crosses)
                return RaycastThroughLinks(*Contacts.Queries, Links->Links, Links->Sets, from, direction, length,
                                           Contacts.Filter, kParticleLinkEntry);
        }
        return { .Hit = Contacts.Queries->Raycast(from, direction, length, Contacts.Filter), .Through = std::nullopt };
    }

    // With no ray to spend, the aperture the chord reaches while it has yet to cross one.
    [[nodiscard]] std::optional<LinkContinuation> AheadOnPath(const Vec3d& from, const Vec3d& to,
                                                              const ParticlePassing* passing) const
    {
        if constexpr (kLinking)
            if (passing != nullptr && passing->To == kNoStateSlot)
                return Links->Ahead(from, to);
        return std::nullopt;
    }

    // A colliding particle's path is a chord already: its rest is carried through the mapping,
    // as a bounce reflects it, its whole-step velocity turned with it. False, counted, when it
    // has nowhere to go on in.
    bool Carry(const ResolvedLink& link, DockSide entered, const Transform3f& mapping, const Vec3d& exit, Vec3d& from, Vec3d& to,
               Vec3d& velocity, ParticlePassing& passing)
    {
        passing.To = Links->Destination(passing.From, link, entered);
        if (passing.To == kNoStateSlot)
        {
            ++Stats.RefusedCrossings;
            return false;
        }
        passing.Link = &link;
        passing.Entered = entered;
        from = exit;
        to = mapping.TransformPoint(to);
        velocity = mapping.Rotation.RotateVector(velocity);
        return true;
    }

    // Flown exactly to where its chord crosses, carried through the mapping, then flown the
    // rest of the step the way it falls there. Destroyed, counted, with nowhere to go.
    ContactOutcome FlyThrough(std::uint32_t seed, float age, float seconds, const Vec3d& acceleration, const Vec3d& from,
                              const Vec3d& start, Vec3d& to, Vec3d& velocity, ParticlePassing& passing)
    {
        const std::optional<LinkContinuation> through = Links->Ahead(from, to);
        if (!through)
            return ContactOutcome::Moving;
        passing.To = Links->Destination(passing.From, *through->Link, through->Entered);
        if (passing.To == kNoStateSlot)
        {
            ++Stats.RefusedCrossings;
            return ContactOutcome::Destroyed;
        }
        const float before = through->Crossing.Fraction * seconds;
        const ParticleFlight near = Fly(from, start, acceleration, seed, age, before);
        const ParticleFlight far = Fly(through->Mapping.TransformPoint(near.Position),
                                       through->Mapping.Rotation.RotateVector(near.Velocity),
                                       FallBy(Links->StateGravityFrame(passing.To)).Acceleration, seed, age + before,
                                       seconds - before);
        to = far.Position;
        velocity = far.Velocity;
        return ContactOutcome::Moving;
    }

    [[nodiscard]] ParticleFlight Fly(const Vec3d& from, const Vec3d& velocity, const Vec3d& acceleration,
                                     std::uint32_t seed, float age, float seconds) const
    {
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, seconds);
        ParticleFlight flight{ from + velocity * motion.VelocityGain + acceleration * motion.AccelerationGain,
                               velocity * motion.Decay + acceleration * motion.VelocityGain };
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

    // Whether a contact of the particle gets what `share` counts. Its seed decides alike for its effect and its mark.
    [[nodiscard]] bool AdmitContact(std::uint32_t seed, ParticleContactShare& share) const
    {
        if (ParticleUnit(seed, ParticleDraw::Contact) >= Definition.Collision.ContactChance)
            return false;
        if (share.Taken == share.Most)
        {
            ++share.Refused;
            return false;
        }
        ++share.Taken;
        return true;
    }

    [[nodiscard]] std::uint64_t ContactSeed(std::uint32_t seed) const
    {
        std::uint64_t mixed = Contacts.InstanceSeed ^ (static_cast<std::uint64_t>(seed) << 32 | Emitter);
        const std::uint64_t contactSeed = SplitMix64(mixed);
        return contactSeed != 0 ? contactSeed : 1;
    }

    void AnswerContact(std::uint32_t seed, const Vec3d& point, const Vec3d& normal, EntityId struck,
                       const GravityFrame& gravityFrame)
    {
        Stats.UnresolvedEffects += Contacts.EffectUnresolved ? 1 : 0;
        if (Contacts.Effect.IsValid() && AdmitContact(seed, Contacts.Effects))
            Contacts.Requests->push_back({ .Effect = Contacts.Effect,
                                           .Point = point,
                                           .Normal = normal,
                                           .Seed = ContactSeed(seed),
                                           .Scale = Scale,
                                           .Color = Contacts.InstanceColor,
                                           .GravityFrame = gravityFrame,
                                           .Depth = Contacts.EffectDepth });
        if (Contacts.LeavesMark && AdmitContact(seed, Contacts.Marks))
            Contacts.MarksToLeave->push_back({ .Mark = Contacts.Mark,
                                               .Place = { .Point = point,
                                                          .Normal = normal,
                                                          .Target = struck,
                                                          .Seed = ContactSeed(seed),
                                                          .Scale = Scale,
                                                          .Priority = DecalMarkPriority::Optional } });
    }

    void Include(const Vec3d& position)
    {
        Lowest = Vec3d(std::min(Lowest.X, position.X), std::min(Lowest.Y, position.Y), std::min(Lowest.Z, position.Z));
        Highest = Vec3d(std::max(Highest.X, position.X), std::max(Highest.Y, position.Y),
                        std::max(Highest.Z, position.Z));
    }

    void Remove(std::size_t index)
    {
        if constexpr (kLinking)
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
        const double distance = static_cast<double>(PathLength<kLinking>(Motion));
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
        [[maybe_unused]] PathPoint at{};
        Vec3d axis = Motion.Axis;
        Vec3d inherited = Motion.Velocity;
        if constexpr (kLinking)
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
        const bool nearSide = kLinking && at.NearSide && NearSide != kNoStateSlot;
        const ParticleEmitterState& into = nearSide ? Links->State(NearSide) : State;
        if (into.Count % BlockSize == 0 && Pool.FreeBlocks() == 0)
        {
            ++Stats.RefusedParticles;
            return;
        }
        ++Stats.Spawned;
        const ParticleMotionStep motion = ParticleMotionOver(Definition.Drag, age);
        const ParticleFall fall = FallWhereSpawned(nearSide);
        const Vec3d a = fall.Acceleration;
        const Vec3d start = sample.Velocity * Scale + inherited * Definition.InheritVelocity;
        const Vec3d origin = kLinking ? at.Origin : PointAlong(Motion.From, Motion.To, fraction);
        const Vec3d spawned = origin + sample.Offset * Scale;
        Vec3d position = spawned + start * motion.VelocityGain + a * motion.AccelerationGain;
        Vec3d velocity = start * motion.Decay + a * motion.VelocityGain;
        if (Definition.Turbulence > 0.0f)
            position += ParticleTurbulenceBetween(Definition, seed, 0.0f, age);
        [[maybe_unused]] ParticlePassing passing{ .From = nearSide ? NearSide : Slot };
        ContactOutcome outcome = ContactOutcome::Moving;
        if constexpr (kLinking)
        {
            if (Contacts.Queries != nullptr)
                outcome = Sweep(seed, ContactRadius(seed, age * inverseLifetime), fall, spawned, position, velocity,
                                Crosses ? &passing : nullptr);
            else if (Crosses)
                outcome = FlyThrough(seed, 0.0f, age, a, spawned, start, position, velocity, passing);
        }
        else if (Contacts.Queries != nullptr)
            outcome = Sweep(seed, ContactRadius(seed, age * inverseLifetime), fall, spawned, position, velocity, nullptr);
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
        if constexpr (kLinking)
        {
            const std::uint32_t goesTo = passing.To != kNoStateSlot ? passing.To : passing.From;
            const bool own = goesTo == Slot;
            // Only a crossing can need a block the check above did not ask for.
            if (!(own ? Append(Pool, Columns, State, particle) : Links->Arrive(goesTo, particle)))
            {
                --Stats.Spawned;
                ++Stats.RefusedParticles;
                return;
            }
            if (own)
                Include(position);
            Stats.Crossings += passing.To != kNoStateSlot ? 1 : 0;
        }
        else
        {
            // The check above found it a block.
            (void)Append(Pool, Columns, State, particle);
            Include(position);
        }
        ++Live;
    }

    ParticleBlockPool& Pool;
    ParticleUpdateStats& Stats;
    std::uint32_t& Live;
    const ParticleEmitterDefinition& Definition;
    ParticleEmitterState& State;
    std::uint64_t EffectSeed;
    float Scale;
    std::uint32_t Emitter;
    const ParticleStepMotion& Motion;
    ParticleStepContacts& Contacts;
    ParticleFall StateFall;
    ParticleColumns Columns;
    std::uint32_t BlockSize;
    double StepSeconds = 0.0;
    double EmissionScale = 1.0;
    double StepStart = 0.0;
    double StepEnd = 0.0;
    Vec3d Lowest = ParticleMovedBounds{}.Lowest;
    Vec3d Highest = ParticleMovedBounds{}.Highest;
    // Set by PassLinks; read by a kLinking step alone.
    ParticleInstanceLinks* Links = nullptr;
    std::uint32_t Slot = 0;
    std::uint32_t NearSide = kNoStateSlot;
    bool Crosses = false;
};
} // namespace

ParticleLinkedStates& AcquireLinkedStates(std::vector<ParticleLinkedStates>& table, std::vector<std::uint32_t>& free,
                                  std::uint32_t capacity, ParticleEffectInstance& instance)
{
    if (instance.Linked != kNoLinkedStates)
        return table[instance.Linked];
    if (!free.empty())
    {
        instance.Linked = free.back();
        free.pop_back();
        table[instance.Linked] = {};
        return table[instance.Linked];
    }
    table.reserve(capacity);
    assert(table.size() < capacity);
    instance.Linked = static_cast<std::uint32_t>(table.size());
    return table.emplace_back();
}

ParticleInstanceLinks::ParticleInstanceLinks(std::span<const ResolvedLink> links, const LocalCollisionSets* sets,
                                             ParticleEffectInstance& instance, std::vector<ParticleLinkedStates>& table,
                                             std::vector<std::uint32_t>& free, std::uint32_t capacity,
                                             ParticleBlockPool& pool)
    : Links(links)
    , Sets(sets)
    , Instance(instance)
    , Table(table)
    , Free(free)
    , Capacity(capacity)
    , Pool(pool)
    , Columns(pool.Columns())
{
    Arrivals.fill(Aabb3d::Empty());
}

ParticleEmitterState& ParticleInstanceLinks::State(std::uint32_t slot)
{
    return slot < kMaxParticleEmitters ? Instance.Emitters[slot]
                                       : Table[Instance.Linked].States[slot - kMaxParticleEmitters].State;
}

const GravityFrame& ParticleInstanceLinks::StateGravityFrame(std::uint32_t slot) const
{
    return slot < kMaxParticleEmitters ? Instance.Frame.GravityFrame
                                       : Table[Instance.Linked].States[slot - kMaxParticleEmitters].GravityFrame;
}

const Vec3d& ParticleInstanceLinks::StateAxis(std::uint32_t slot) const
{
    return slot < kMaxParticleEmitters ? Instance.Frame.Axis
                                       : Table[Instance.Linked].States[slot - kMaxParticleEmitters].Axis;
}

const ResolvedLink& ParticleInstanceLinks::Find(LinkId link) const
{
    const auto found = std::ranges::lower_bound(Links, link.Value, {}, [](const ResolvedLink& each) { return each.Id.Value; });
    assert(found != Links.end() && found->Id == link);
    return *found;
}

std::uint32_t ParticleInstanceLinks::Destination(std::uint32_t from, const ResolvedLink& link, DockSide entered)
{
    const GravityFrame past = GravityFramePast(link, entered, StateGravityFrame(from));
    std::uint32_t emitter = from;
    ParticleLinkedStates& linked = AcquireLinkedStates(Table, Free, Capacity, Instance);
    if (from >= kMaxParticleEmitters)
    {
        const ParticleLinkedState& state = linked.States[from - kMaxParticleEmitters];
        emitter = state.Emitter;
        if (state.Link == link.Id && state.Entered == OtherSide(entered)
            && FallAlike(past, Instance.Frame.GravityFrame))
            return emitter;
    }
    const std::uint32_t found = FindLinkedState(linked, emitter, link.Id, entered, past);
    if (found != kNoStateSlot)
        return kMaxParticleEmitters + found;
    if (linked.Count == kMaxLinkedParticleStates)
        return kNoStateSlot;
    linked.States[linked.Count] = ParticleLinkedState{
        .Link = link.Id,
        .Entered = entered,
        .Emitter = emitter,
        .GravityFrame = past,
        .Axis = MappingFrom(link, entered).Rotation.RotateVector(StateAxis(from)),
        .State = { .StripBroken = true },
    };
    return kMaxParticleEmitters + linked.Count++;
}

bool ParticleInstanceLinks::Arrive(std::uint32_t slot, const ParticleRecord& particle)
{
    ParticleEmitterState& state = State(slot);
    if (!Append(Pool, Columns, state, particle))
        return false;
    state.FastestSquared = std::max(state.FastestSquared, particle.Velocity.SqrMagnitude());
    Aabb3d& bounds = Stepped[slot] ? state.Bounds : Arrivals[slot];
    bounds.ExpandToInclude(particle.Position);
    return true;
}

Aabb3d ParticleInstanceLinks::Stepping(std::uint32_t slot)
{
    Stepped[slot] = true;
    return Arrivals[slot];
}

ParticleStepContacts ParticleRuntime::ContactsOf(const ParticleEffectInstance& instance, std::uint32_t emitter,
                                                 const ParticleEnvironment& environment)
{
    const EffectSlot& slot = Effects[instance.EffectSlot];
    const ParticleCollisionDefinition& collision = slot.Effect->Emitters[emitter].Collision;
    const std::uint32_t rays = RaysLeft - std::min(RaysLeft, RaysHeld);
    const bool tooDeep = instance.Depth >= kMaxParticleEffectDepth;
    return { .Queries = environment.Collision,
             .Filter = { .IncludeTriggers = false, .IncludeCharacters = collision.HitsCharacters },
             .Rays = collision.MaxRays > 0 ? std::min(rays, collision.MaxRays) : rays,
             .InstanceSeed = instance.Seed,
             .InstanceColor = instance.Color,
             .Effect = slot.ContactEffectAssets[emitter],
             .EffectUnresolved = !collision.ContactEffect.empty() && !slot.ContactEffectAssets[emitter].IsValid(),
             .EffectDepth = static_cast<std::uint8_t>(instance.Depth + 1),
             .Effects = { .Most = tooDeep ? 0 : ContactEffectsLeft },
             .Requests = &Requests,
             .LeavesMark = !collision.ContactMark.empty(),
             .Mark = slot.ContactMarkAssets[emitter],
             .Marks = { .Most = ContactMarksLeft },
             .MarksToLeave = &MarksToLeave };
}

void ParticleRuntime::TakeWhatContactsUsed(const ParticleStepContacts& contacts)
{
    RaysLeft -= contacts.Cast;
    ContactEffectsLeft -= contacts.Effects.Taken;
    ContactMarksLeft -= contacts.Marks.Taken;
    Stats.ContactEffects += contacts.Effects.Taken;
    Stats.RefusedContactEffects += contacts.Effects.Refused;
    Stats.ContactMarks += contacts.Marks.Taken;
    Stats.RefusedContactMarks += contacts.Marks.Refused;
}

template <bool kMayLink>
void ParticleRuntime::Step(ParticleEffectInstance& instance, double seconds, double elapsed,
                           const ParticleEnvironment& environment)
{
    const EffectSlot& slot = Effects[instance.EffectSlot];
    const ParticleEffect& effect = *slot.Effect;
    const double step = instance.Fresh ? 0.0 : seconds;
    const bool linking = kMayLink && !environment.Links.empty() && instance.Space == ParticleSimulationSpace::World;
    const ParticleStepMotion motion = linking ? ParticleStepMotionOf<true>(instance, elapsed, environment, PassageOf(instance))
                                              : ParticleStepMotionOf<false>(instance, elapsed, environment);
    const bool emitting = instance.Emission == ParticleEmission::Playing && IsPresented(instance);
    const bool transient = instance.Kind == ParticleInstanceKind::Transient;
    // `holding` is what the state held before any state stepped; `links` is set for a linking step.
    const auto stepState = [&](auto linkingStep, const ParticleSteppedState& stepped, std::uint32_t holding,
                               ParticleInstanceLinks* links, std::uint32_t stateSlot) {
        constexpr bool kLinking = decltype(linkingStep)::value;
        const auto& [emitter, state, gravityFrame, home] = stepped;
        const ParticleEmitterDefinition& definition = effect.Emitters[emitter];
        const bool collides = ParticleStateCollides(instance, definition, environment);
        ParticleStepContacts contacts;
        if (collides)
        {
            // Particles that arrived since the rays were planned hold none of them.
            RaysHeld -= RaysHeldFor(instance, definition, state, home, holding);
            contacts = ContactsOf(instance, emitter, environment);
        }
        const ParticleMovedBounds* movedAhead = nullptr;
        if (NextMoved < Moved.size() && Moved[NextMoved].State == &state)
            movedAhead = &Moved[NextMoved++].Bounds;
        const auto began = collides ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const ParticleStateStep stateStep{ .Pool = Pool,
                                           .Stats = Stats,
                                           .Live = Live,
                                           .Definition = definition,
                                           .State = state,
                                           .GravityFrame = gravityFrame,
                                           .EffectSeed = instance.Seed,
                                           .Scale = instance.Scale,
                                           .Emitter = emitter,
                                           .Motion = motion,
                                           .Contacts = contacts };
        const ParticleStateRun run{ .Seconds = step,
                                    .Emitting = home && emitting && !(definition.Endless && transient),
                                    .EmissionScale = instance.EmissionScale,
                                    .MovedAhead = movedAhead,
                                    .Moving = holding };
        EmitterStep<kLinking> stepper(stateStep);
        if constexpr (kLinking)
        {
            std::uint32_t nearSide = kNoStateSlot;
            if (home && motion.Passage != nullptr)
                if (const std::uint32_t found =
                        FindLinkedState(LinkedTable[instance.Linked], emitter, motion.Passage->Link,
                                        OtherSide(motion.Passage->Entered), motion.Passage->GravityFrameBefore);
                    found != kNoStateSlot)
                    nearSide = kMaxParticleEmitters + found;
            stepper.PassLinks(*links, stateSlot, nearSide);
        }
        stepper.Run(run);
        if (!collides)
            return;
        TakeWhatContactsUsed(contacts);
        Stats.CollideMilliseconds +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    };

    const auto ownState = [&](std::uint32_t emitter) {
        return ParticleSteppedState{ emitter, instance.Emitters[emitter], instance.Frame.GravityFrame, true };
    };
    [[maybe_unused]] const auto linkedState = [&](std::uint32_t linked) {
        ParticleLinkedState& state = LinkedTable[instance.Linked].States[linked];
        return ParticleSteppedState{ state.Emitter, state.State, state.GravityFrame, false };
    };

    if constexpr (kMayLink)
    {
        if (linking)
        {
            ParticleInstanceLinks links(environment.Links, environment.LocalCollision, instance, LinkedTable, FreeLinked,
                                Bounds.Effects, Pool);
            // A state is given particles by the states stepped before it, and moves only those it held before.
            std::array<std::uint32_t, ParticleInstanceLinks::kStates> held{};
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                held[emitter] = instance.Emitters[emitter].Count;
            const std::span<const ParticleLinkedState> before = LinkedStatesOf(instance);
            for (std::uint32_t linked = 0; linked < before.size(); ++linked)
                held[kMaxParticleEmitters + linked] = before[linked].State.Count;
            for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
                stepState(std::true_type{}, ownState(emitter), held[emitter], &links, emitter);
            // Then the linked states, those its crossings make as the step goes included.
            for (std::uint32_t linked = 0; instance.Linked != kNoLinkedStates && linked < LinkedTable[instance.Linked].Count;
                 ++linked)
                stepState(std::true_type{}, linkedState(linked), held[kMaxParticleEmitters + linked], &links,
                          kMaxParticleEmitters + linked);
            instance.Path = ParticleStepPath::Straight;
        }
        else
        {
            // What passed a link before the links went lives out its life where it is. One call
            // site, so the step inlines into this loop.
            const std::uint32_t linkedCount = instance.Linked != kNoLinkedStates ? LinkedTable[instance.Linked].Count : 0;
            for (std::uint32_t stateSlot = 0; stateSlot < instance.EmitterCount + linkedCount; ++stateSlot)
            {
                const ParticleSteppedState stepped = stateSlot < instance.EmitterCount
                                                       ? ownState(stateSlot)
                                                       : linkedState(stateSlot - instance.EmitterCount);
                stepState(std::false_type{}, stepped, stepped.State.Count, nullptr, stateSlot);
            }
        }
    }
    else
    {
        // With no linked state held anywhere, an instance is its emitters' states.
        for (std::uint32_t emitter = 0; emitter < instance.EmitterCount; ++emitter)
            stepState(std::false_type{}, ownState(emitter), instance.Emitters[emitter].Count, nullptr, emitter);
    }
    if constexpr (kMayLink)
        if (instance.Linked != kNoLinkedStates) [[unlikely]]
            ReleaseEmptyLinked(instance);
    instance.StepFrom = instance.Frame.Origin;
    instance.Fresh = false;
}

void ParticleRuntime::StepInstances(double seconds, double elapsed, const ParticleEnvironment& environment)
{
    // With no link active and no linked state held, no instance tests for either; with links
    // active, an instance FindApertures found clear of them steps the same way.
    if (environment.Links.empty() && !HoldsLinkedStates())
        Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
            if (instance.Activity == ParticleActivity::Stepping)
                Step<false>(instance, seconds, elapsed, environment);
        });
    else
        Instances.ForEach([&](ParticleEffectHandle, ParticleEffectInstance& instance) {
            if (instance.Activity != ParticleActivity::Stepping)
                return;
            if (!environment.Links.empty() && !instance.StepsLinks && instance.Linked == kNoLinkedStates)
                Step<false>(instance, seconds, elapsed, environment);
            else
                Step<true>(instance, seconds, elapsed, environment);
        });
}

ParticleMovedBounds MoveParticleState(const ParticleStateStep& step, bool linking, float seconds, std::uint32_t block,
                                      std::uint32_t count)
{
    return linking ? EmitterStep<true>(step).MoveFrom(seconds, block, count)
                   : EmitterStep<false>(step).MoveFrom(seconds, block, count);
}
