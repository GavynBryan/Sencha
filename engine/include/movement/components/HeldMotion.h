#pragma once

#include <core/metadata/ScalarGroup.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>
#include <movement/LocomotionModeId.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

//=============================================================================
// Motion a holder keeps a character in while it holds it: a burst of velocity,
// a tether to an anchor, a locomotion mode. Every character carries the slots;
// a slot whose Owner is unset holds nothing. Holders acquire and release them
// through the movement leases (docs/gameplay/movement.md, "Held motion").
//
// Each kind is two halves. What is held -- the slots below -- is what the
// holder asked for, written only when it takes or lets go. How far it has run is
// the kind's progress, written only by its step. A client that predicts its own
// pawn records what was held on each tick and replays a correction with it, and
// puts back the authority's progress, so a replayed tick does what the live one
// did ("Held motion on a predicting client").
//=============================================================================

inline constexpr std::size_t kMotionBurstCapacity = 2;

// Which taking of a slot a hold is: its holder's key and the tick it was taken
// on, which name it alike on every machine. Never zero, which is no hold.
[[nodiscard]] std::uint64_t HeldMotionHold(const LeaseOwner& owner, std::uint64_t tick);

// A velocity the character is driven at: a lunge, a dash, a launch.
struct MotionBurst
{
    LeaseOwner Owner;
    std::uint64_t Hold = 0;
    Vec3d Velocity = Vec3d::Zero();
    // Actor seconds it lasts, when it Expires; otherwise held until let go.
    float Seconds = 0.0f;
    bool Expires = false;
    // The velocity's part along the up axis drives the up channel too.
    bool Rises = false;
};

struct SENCHA_COMPONENT("sencha.motion_bursts") MotionBursts
{
    MotionBurst Slots[kMotionBurstCapacity] = {};
};

struct MotionBurstHolds
{
    std::uint64_t Values[kMotionBurstCapacity] = {};

    friend bool operator==(const MotionBurstHolds&, const MotionBurstHolds&) = default;
};

struct MotionBurstSeconds
{
    float Values[kMotionBurstCapacity] = {};

    friend bool operator==(const MotionBurstSeconds&, const MotionBurstSeconds&) = default;
};

template <>
struct PackedScalarGroup<MotionBurstHolds>
{
    static constexpr std::size_t Count = kMotionBurstCapacity;
    using Component = std::uint64_t;
};

template <>
struct PackedScalarGroup<MotionBurstSeconds>
{
    static constexpr std::size_t Count = kMotionBurstCapacity;
    using Component = float;
};

// How far each burst has run: for the hold in each entry, the actor seconds it
// has driven the character and whether its time is up. Owner-only, as the owner
// is the one machine that steps it again.
struct SENCHA_COMPONENT("sencha.motion_burst_progress")
       SENCHA_SCHEMA("MotionBurstProgress")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
MotionBurstProgress
{
    SENCHA_FIELD("holds")
    SENCHA_OWNER_ONLY
    MotionBurstHolds Holds;

    SENCHA_FIELD("seconds")
    SENCHA_OWNER_ONLY
    MotionBurstSeconds Seconds;

    // Bit `n`: entry `n`'s time is up.
    SENCHA_FIELD("spent")
    SENCHA_OWNER_ONLY
    std::uint8_t SpentBits = 0;
};

inline constexpr std::size_t kLeashCapacity = 2;

// A rope from the character to an anchor: longer than Length, it pulls the
// character toward the anchor at Speed. An anchor entity is followed while it
// lives, and nothing pulls after; with none, Point is the anchor. One
// that Arrives is a reel: reaching Length it stops the character dead and ends.
struct Tether
{
    LeaseOwner Owner{};
    std::uint64_t Hold = 0;
    EntityId Anchor{};
    Vec3d Point = Vec3d::Zero();
    float Length = 0.0f;
    float Speed = 0.0f;
    bool Arrives = false;
};

// What ropes the character is on. The active one is what it is doing, such as a
// reel. Leashes hold it only while nothing else does, the tightest first.
struct SENCHA_COMPONENT("sencha.tether_session") TetherSession
{
    Tether Active;
    Tether Leashes[kLeashCapacity] = {};
};

// Whether the active tether's reel has arrived, for the hold it was taken as.
// A leash keeps nothing: what it does follows from where its ends are.
struct SENCHA_COMPONENT("sencha.tether_progress")
       SENCHA_SCHEMA("TetherProgress")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
TetherProgress
{
    SENCHA_FIELD("hold")
    SENCHA_OWNER_ONLY
    std::uint64_t Hold = 0;

    SENCHA_FIELD("arrived")
    SENCHA_OWNER_ONLY
    bool Arrived = false;
};

// The mode a holder put the character in, which letting go returns to free.
struct SENCHA_COMPONENT("sencha.locomotion_mode_lease") LocomotionModeLease
{
    LeaseOwner Owner;
    LocomotionModeId Mode;
};

static_assert(std::is_trivially_copyable_v<MotionBursts>);
static_assert(std::is_trivially_copyable_v<MotionBurstProgress>);
static_assert(std::is_trivially_copyable_v<TetherSession>);
static_assert(std::is_trivially_copyable_v<TetherProgress>);
static_assert(std::is_trivially_copyable_v<LocomotionModeLease>);

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/HeldMotion.sencha.h>
#endif
