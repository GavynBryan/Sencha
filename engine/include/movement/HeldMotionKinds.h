#pragma once

#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <span>
#include <string_view>
#include <vector>

class World;
struct MotionAxisOverride;

// One step of one character's held motion of one kind.
struct HeldMotionStepInput
{
    World& Entities;
    EntityId Character;
    // Where the kind forces the motion it holds the character to.
    MotionAxisOverride& Overrides;
    // Actor seconds.
    float Seconds = 0.0f;
    // The unit up this step's locomotion answered with.
    Vec3d Up = Vec3d::Up();
};

using HeldMotionStepFn = void (*)(const HeldMotionStepInput& step);
using HeldMotionLetGoFn = void (*)(World& world, EntityId character);
using HeldMotionKeepOwnFn = void (*)(World& world, EntityId character, const void* ownProgress);

// A kind of motion a holder keeps a character in. Holds is the component its
// leases write and Progress the one its step writes, both of which a predicting
// client records on each tick. Step advances it by one step, writing only the
// progress and the overrides, as replay runs it too. LetGoOfFinished, run by the
// live tick alone, empties the holds its step finished, as a timed burst's whose
// time is up. KeepOwnProgress is given the client's own progress, as its record
// has it, where a replay begins: for a hold the authority's progress does not
// know, it keeps the client's.
struct HeldMotionKind
{
    std::string_view Name;
    ComponentTypeId Holds;
    ComponentTypeId Progress;
    HeldMotionStepFn Step = nullptr;
    HeldMotionLetGoFn LetGoOfFinished = nullptr;
    HeldMotionKeepOwnFn KeepOwnProgress = nullptr;
};

//=============================================================================
// HeldMotionKinds
//
// Every kind of held motion, in the order a step applies them: a later kind's
// force replaces an earlier one's (docs/gameplay/movement.md, "Held motion").
// A World resource, so the live tick, the record a predicting client keeps and
// a correction's replay all walk the same list. The engine's kinds are burst
// and tether, registered with movement (movement/HeldMotionStep.h).
//=============================================================================
class HeldMotionKinds
{
public:
    void Add(const HeldMotionKind& kind) { Kinds.push_back(kind); }
    [[nodiscard]] std::span<const HeldMotionKind> All() const { return Kinds; }

private:
    std::vector<HeldMotionKind> Kinds;
};
