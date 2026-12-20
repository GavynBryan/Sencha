#pragma once

#include <movement/LocomotionStep.h>
#include <movement/components/MotionChannels.h>

// On the ground and in the air: the wish across the ground, gravity along it.
[[nodiscard]] LocomotionOutput StepFreeLocomotion(const LocomotionStepInput& input);
