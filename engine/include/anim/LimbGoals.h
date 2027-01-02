#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

inline constexpr std::size_t kMostLimbGoals = 8;
// In place of a limb's name: every limb that does what the goal asks.
inline constexpr std::uint32_t kEveryLimb = 0;
inline constexpr std::uint32_t kNoSocket = 0;

enum class LimbGoalKind : std::uint8_t
{
    Look,
    Reach,
};

// What one holder wants a limb to face or to reach. Names are kept as their NameWireKey.
struct LimbGoal
{
    LeaseOwner Owner{};
    EntityId Target{};
    Vec3d Point{}; // in the world, where there is no target
    std::uint32_t Limb = kEveryLimb;
    std::uint32_t Socket = kNoSocket; // of the target
    std::uint32_t Sequence = 0; // from one; the higher of two that want a limb has it
    LimbGoalKind Kind = LimbGoalKind::Look;
    bool AtTarget = false;
};

// On a character with a rig, every goal that is held for its limbs, in no order.
struct SENCHA_COMPONENT("sencha.limb_goals") LimbGoals
{
    LimbGoal Held[kMostLimbGoals] = {};
    std::uint32_t LastSequence = 0;
    std::uint8_t Count = 0;
};

static_assert(std::is_trivially_copyable_v<LimbGoals>, "LimbGoals must be trivially copyable to live in ECS chunks");

// The goal takes the place of one its owner holds of the same kind. False, with nothing held, when there is no room.
bool HoldLimbGoal(LimbGoals& goals, LimbGoal goal);
// Changes what the owner's goal of that kind is, without making it a newer one. False when they hold none.
bool MoveLimbGoal(LimbGoals& goals, LimbGoal goal);
void LetGoOfLimbGoal(LimbGoals& goals, const LeaseOwner& owner, LimbGoalKind kind);

#if !defined(SENCHA_CODEGEN)
#  include <anim/LimbGoals.sencha.h>
#  include <anim/LimbGoalsWire.h>
#endif
