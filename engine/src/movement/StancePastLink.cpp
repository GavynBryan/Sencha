#include <movement/StancePastLink.h>

#include <math/geometry/3d/AimAngles.h>

StancePastLink StancePast(LinkGravity linkGravity, const Quatf& mappingRotation, const Vec3d& entryNormal,
                          const GravityFrame& gravity, const LookOrientation& look)
{
    if (linkGravity == LinkGravity::Carried)
        return { .Gravity = CarriedGravityFrame(gravity, mappingRotation), .Look = { .Aim = { look.Yaw, look.Pitch } } };
    const Quatf aimRotation = AimRotationThrough(mappingRotation, entryNormal, UpOf(gravity));
    return { .Gravity = gravity,
             .Look = TurnedLook(look, TurnInFrame(gravity, aimRotation)),
             .AimRotation = aimRotation };
}
