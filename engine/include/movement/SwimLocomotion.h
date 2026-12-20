#pragma once

#include <movement/LocomotionStep.h>
#include <movement/LocomotionModeId.h>
#include <movement/components/MotionChannels.h>

#include <utility>
#include <vector>

struct FixedLogicContext;

// The mode a character belongs in for how deep it stands (docs/gameplay/movement.md, "Swimming"):
// its own, unless that is the free mode in deep fluid or the swim mode out of it.
[[nodiscard]] LocomotionModeId SwimModeFor(const World& world, EntityId entity);

// Through fluid, in every direction: the wish with its rise, weight cancelled as far as the body is
// under, the flow as a carry, and a climb out over a ledge while a jump is held.
[[nodiscard]] LocomotionOutput StepSwimLocomotion(const World& world, EntityId entity,
                                                  const LocomotionStepInput& input);

// Asks for SwimModeFor's answer for every character simulated here that is in another mode.
class SwimModeRequestSystem
{
public:
    void FixedLogic(FixedLogicContext& ctx);

private:
    std::vector<std::pair<EntityId, LocomotionModeId>> Moving;
};
