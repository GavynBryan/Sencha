#include <controller/ControllerComponentRegistration.h>

#include <world/relocation/RelocationRules.h>

namespace
{
    void TurnLook(LookOrientation& look, const RelocationFrame& frame)
    {
        const AimAngles turned = TurnedLook(look, frame.Mapping.Rotation).Aim;
        ApplyLook(look, turned.Yaw, turned.Pitch);
    }
}

void RegisterControllerRelocation(World& world)
{
    SetRelocationRule<LookOrientation>(world, RelocationRuleKind::Maps, &RelocateValue<LookOrientation, &TurnLook>);
}
