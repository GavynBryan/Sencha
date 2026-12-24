#include <world/GravityVerbs.h>

#include <ecs/World.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <time/SimClock.h>
#include <world/GravityFrameChanges.h>

#include <cmath>

VerbAdmission GravityOperations::Set(const VerbInvocation& invocation, EntityId target, Vec3d up)
{
    // Under this the squares of its components lose their digits, and the direction with them.
    constexpr float kShortestUp = 1.0e-17f;
    const float length = up.Magnitude();
    if (!std::isfinite(length) || length < kShortestUp)
        return VerbAdmission::InvalidArguments;
    const GravityFrameCause cause{ .Name = "entity.gravity.set", .Source = invocation.Instigator,
                                   .Tick = Clock->TimeOfTick(invocation.Tick).TickIndex };
    return SetGravityAndTurnBody(*Entities, target, ShortestTurnFromUp(up / length), cause) ? VerbAdmission::Accepted
                                                                                            : VerbAdmission::Refused;
}
