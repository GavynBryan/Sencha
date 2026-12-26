#include <camera/CameraEffectStep.h>

double CameraEffectStep::Advance(EntityId camera, const PresentationClock& now)
{
    const double seconds = now.Seconds();
    const double elapsed = Continues(camera) ? seconds - Seconds : 0.0;
    Camera = camera;
    Seconds = seconds;
    Stepped = true;
    return elapsed > 0.0 ? elapsed : 0.0;
}
