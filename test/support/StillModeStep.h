#pragma once

#include <movement/LocomotionStep.h>
#include <movement/components/MotionChannels.h>

// For tests about entering and leaving a mode, which do not mind how it moves.
inline LocomotionOutput StillModeStep(const World&, EntityId, const LocomotionStepInput&)
{
    return LocomotionOutput{ .GravityScale = 0.0f };
}
