#include <world/GravityVerbs.h>

#include <ecs/World.h>
#include <math/geometry/3d/UprightAlong.h>
#include <time/SimClock.h>
#include <world/GravityFrameChanges.h>

#include <cmath>

VerbAdmission GravityOperations::Set(const VerbInvocation& invocation, EntityId target, Vec3d up)
{
    constexpr float shortest = 1.0e-3f;
    const float length = up.Magnitude();
    if (!std::isfinite(length) || length < shortest)
        return VerbAdmission::InvalidArguments;
    const GravityFrameCause cause{ .What = "entity.gravity.set", .Source = invocation.Instigator,
                                   .Tick = Clock->TimeOfTick(invocation.Tick).TickIndex };
    return SetGravityFrame(*Entities, target, UprightAlong(up / length), cause) ? VerbAdmission::Accepted
                                                                                : VerbAdmission::Refused;
}
