#pragma once

#include <particles/ParticleRuntime.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// One emitter state's step, and ParticleRuntime::Step over an instance's states, kept in a
// unit of their own so the step inlines (docs/particles/runtime.md, "Through a link").

inline constexpr std::uint32_t kNoStateSlot = 0xFFFFFFFFu;

// The apertures a particle enters, whichever query decides it.
inline constexpr LinkEntry kParticleLinkEntry = LinkEntry::Shown;

// What the emitter did over one step, in the space its particles are stored in.
struct ParticleStepMotion
{
    Vec3d From = Vec3d::Zero();
    Vec3d To = Vec3d::Zero();
    Vec3d Axis = Vec3d::Up();
    // Of the emitter over the real time between its poses; zero across a jump.
    Vec3d Velocity = Vec3d::Zero();
    // Rotates world-space acceleration into a local-space instance's stored space.
    std::optional<Quatf> ToStored;
    ::Gravity WorldGravity{};
    Vec3d Wind = Vec3d::Zero();
    // Set when the path passes a link: From to its Entry on the near side, its
    // Exit to To on the far. Axis and Velocity are the far side's.
    const ParticlePathPassage* Passage = nullptr;
};

// How many of one thing, effects or marks, an emitter's contacts may ask for in a step, and did.
struct ParticleContactShare
{
    std::uint32_t Most = 0;
    std::uint32_t Taken = 0;
    std::uint32_t Refused = 0;
};

// What one emitter may spend on contacts in a step, and where what they ask for goes.
struct ParticleStepContacts
{
    // Null when the emitter does not collide.
    const PhysicsQueries* Queries = nullptr;
    PhysicsQueryFilter Filter;
    std::uint32_t Rays = 0;
    std::uint32_t Cast = 0;
    std::uint64_t InstanceSeed = 0;

    DataAssetHandle Effect;
    // Named by the emitter but not resident, or endless.
    bool EffectUnresolved = false;
    std::uint8_t EffectDepth = 0;
    ParticleContactShare Effects;
    std::vector<ParticleSpawnRequest>* Requests = nullptr;

    // Set when the emitter names a mark, loaded or not: whoever leaves it says when it cannot be left.
    bool LeavesMark = false;
    DataAssetHandle Mark;
    ParticleContactShare Marks;
    std::vector<ParticleContactMark>* MarksToLeave = nullptr;
};

struct ParticleRecord
{
    Vec3d Position = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
    float Age = 0.0f;
    float InverseLifetime = 0.0f;
    float RestAge = kParticleMoving;
    std::uint32_t Seed = 0;
};

// `passage` is the instance's while its path runs through a link, else null; a step with no
// link in play (`kLinking` false) has none.
template <bool kLinking>
[[nodiscard]] inline ParticleStepMotion ParticleStepMotionOf(const ParticleEffectInstance& instance, double elapsed,
                                                             const ParticleEnvironment& environment,
                                                             [[maybe_unused]] const ParticlePathPassage* passage = nullptr)
{
    ParticleStepMotion motion;
    motion.WorldGravity = environment.Gravity;
    motion.Wind = environment.Wind;
    if (instance.Space != ParticleSimulationSpace::World)
    {
        motion.ToStored = instance.Frame.Rotation.Conjugate();
        return motion;
    }
    motion.From = instance.StepFrom;
    motion.To = instance.Frame.Origin;
    motion.Axis = instance.Frame.Axis;
    Vec3d travelled = motion.To - motion.From;
    if constexpr (kLinking)
        if (passage != nullptr) [[unlikely]]
        {
            motion.Passage = passage;
            travelled = passage->Back.Conjugate().RotateVector(passage->Entry - motion.From) + (motion.To - passage->Exit);
        }
    if (!instance.Fresh && elapsed > 0.0)
        motion.Velocity = travelled * static_cast<float>(1.0 / elapsed);
    return motion;
}

[[nodiscard]] inline bool ParticleStateCollides(const ParticleEffectInstance& instance, const ParticleEmitterDefinition& definition,
                                                 const ParticleEnvironment& environment)
{
    return instance.Space == ParticleSimulationSpace::World && definition.Collision.Enabled
        && environment.Collision != nullptr;
}

[[nodiscard]] inline float FastestSpawnSquared(const ParticleEmitterDefinition& definition,
                                               const ParticleStepMotion& motion)
{
    const float start = definition.Speed.Max + motion.Velocity.Magnitude() * definition.InheritVelocity;
    return start * start;
}

// Two ups worked out by way of different links differ by rounding: this near, in radians, they are one.
inline constexpr float kSameUpRadians = 1.0e-5f;

[[nodiscard]] inline bool FallAlike(const GravityFrame& a, const GravityFrame& b)
{
    return (UpOf(a) - UpOf(b)).SqrMagnitude() <= kSameUpRadians * kSameUpRadians;
}

// The index of the linked state holding `emitter`'s particles that entered `link` at `entered` and fall as
// `gravity` says, or kNoStateSlot.
[[nodiscard]] inline std::uint32_t FindLinkedState(const ParticleLinkedStates& states, std::uint32_t emitter,
                                                   LinkId link, DockSide entered, const GravityFrame& gravity)
{
    for (std::uint32_t linked = 0; linked < states.Count; ++linked)
    {
        const ParticleLinkedState& state = states.States[linked];
        if (state.Emitter == emitter && state.Link == link && state.Entered == entered
            && FallAlike(state.Gravity, gravity))
            return linked;
    }
    return kNoStateSlot;
}

// An instance's linked states, given an entry when it has none. The table holds
// one an instance at most and is reserved to that at once, so no entry moves.
ParticleLinkedStates& AcquireLinkedStates(std::vector<ParticleLinkedStates>& table, std::vector<std::uint32_t>& free,
                                          std::uint32_t capacity, ParticleEffectInstance& instance);

// The links an instance's particles may pass in an update and the states they go on in,
// as slots: each emitter's own, then the linked states (docs/particles/runtime.md, "Through a link").
class ParticleInstanceLinks
{
public:
    static constexpr std::uint32_t kStates = kMaxParticleEmitters + kMaxLinkedParticleStates;

    ParticleInstanceLinks(std::span<const ResolvedLink> links, const LocalCollisionSets* sets,
                          ParticleEffectInstance& instance, std::vector<ParticleLinkedStates>& table,
                          std::vector<std::uint32_t>& free, std::uint32_t capacity, ParticleBlockPool& pool);

    std::span<const ResolvedLink> Links;
    const LocalCollisionSets* Sets = nullptr;

    [[nodiscard]] ParticleEmitterState& State(std::uint32_t slot);
    // Which way the particles of a slot fall.
    [[nodiscard]] const GravityFrame& StateGravity(std::uint32_t slot) const;
    [[nodiscard]] std::optional<LinkContinuation> Ahead(const Vec3d& from, const Vec3d& to) const
    {
        return ContinueThroughLinks(Links, from, to, kParticleLinkEntry);
    }
    [[nodiscard]] const ResolvedLink& Find(LinkId link) const;
    // Its emitter's own state back through the link that brought it, else the linked state for that
    // link, that side and the way it falls past the link, made when first needed; kNoStateSlot past
    // kMaxLinkedParticleStates.
    [[nodiscard]] std::uint32_t Destination(std::uint32_t from, const ResolvedLink& link, DockSide entered);
    // Appends a particle to a slot's chain, its bounds grown by it: false when the pool has no block.
    [[nodiscard]] bool Arrive(std::uint32_t slot, const ParticleRecord& particle);
    // What arrived in a slot before it stepped, which its step did not move; it is stepped now.
    [[nodiscard]] Aabb3d Stepping(std::uint32_t slot);

private:
    ParticleEffectInstance& Instance;
    std::vector<ParticleLinkedStates>& Table;
    std::vector<std::uint32_t>& Free;
    std::uint32_t Capacity = 0;
    ParticleBlockPool& Pool;
    ParticleColumns Columns;
    std::array<Aabb3d, kStates> Arrivals{};
    std::array<bool, kStates> Stepped{};
};

// One of an instance's states, as its step takes them.
struct ParticleSteppedState
{
    std::uint32_t Emitter = 0;
    ParticleEmitterState& State;
    // Which way its particles fall.
    const GravityFrame& Gravity;
    // Its emitter's own, which emits; not a linked one.
    bool Home = true;
};

// What one state's step reads and writes besides the state.
struct ParticleStateStep
{
    ParticleBlockPool& Pool;
    ParticleUpdateStats& Stats;
    std::uint32_t& Live;
    const ParticleEmitterDefinition& Definition;
    ParticleEmitterState& State;
    // Which way the state's particles fall.
    const GravityFrame& Gravity;
    std::uint64_t EffectSeed = 0;
    float Scale = 1.0f;
    std::uint32_t Emitter = 0;
    const ParticleStepMotion& Motion;
    ParticleStepContacts& Contacts;
};

// How one update steps a state: `movedAhead` holds what workers already moved its
// particles to, or is null when the step moves its first `moving` itself.
struct ParticleStateRun
{
    double Seconds = 0.0;
    bool Emitting = false;
    double EmissionScale = 1.0;
    const ParticleMovedBounds* MovedAhead = nullptr;
    std::uint32_t Moving = 0;
};

// Moves `count` particles from the start of `block` as the state's step would when none
// meets an aperture: a worker's share. `linking` is whether its step passes links.
[[nodiscard]] ParticleMovedBounds MoveParticleState(const ParticleStateStep& step, bool linking, float seconds,
                                                    std::uint32_t block, std::uint32_t count);
