#include <projectile/ProjectileRegistration.h>

#include <world/relocation/RelocationRules.h>

namespace
{
    void TurnVelocity(ProjectileMotion& motion, const RelocationFrame& frame)
    {
        motion.Velocity = frame.MapVector(motion.Velocity);
    }

    void CarryLastDrawn(ProjectileMuzzle& muzzle, const RelocationFrame& frame)
    {
        muzzle.LastDrawnAt = frame.MapPosePoint(muzzle.LastDrawnAt);
    }
}

void RegisterProjectileRelocation(World& world)
{
    SetRelocationRule<ProjectileMotion>(world, RelocationRuleKind::Maps,
                                        &RelocateValue<ProjectileMotion, &TurnVelocity>);
    SetRelocationRule<ProjectileMuzzle>(world, RelocationRuleKind::Maps,
                                        &RelocateValue<ProjectileMuzzle, &CarryLastDrawn>);
}
