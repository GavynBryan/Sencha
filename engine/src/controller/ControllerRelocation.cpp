#include <controller/ControllerComponentRegistration.h>

#include <controller/LookOrientation.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>

namespace
{
    void TurnLook(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        LookOrientation& look = *world.TryGet<LookOrientation>(entity);
        const AimAngles turned = TurnedLook(look, TurnInFrame(GravityFrameOf(world, entity), frame.AimRotation)).Aim;
        ApplyLook(look, turned.Yaw, turned.Pitch);
    }
}

void RegisterControllerRelocation(World& world)
{
    SetRelocationRule<LookOrientation>(world, RelocationRuleKind::Maps, &TurnLook);
}
