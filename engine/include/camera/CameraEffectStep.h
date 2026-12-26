#pragma once

#include <ecs/EntityId.h>
#include <presentation/EffectTiming.h>

// For an effect that eases toward a target: the presentation seconds since it last
// stepped the same camera. None the first time a camera is stepped, after another
// was, or when the clock did not move on.
class CameraEffectStep
{
public:
    // False on the first step of `camera`, when the effect starts over.
    [[nodiscard]] bool Continues(EntityId camera) const { return Stepped && camera == Camera; }
    double Advance(EntityId camera, const PresentationClock& now);
    void Reset() { Stepped = false; Camera = {}; }

private:
    EntityId Camera;
    double Seconds = 0.0;
    bool Stepped = false;
};
