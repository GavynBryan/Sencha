#include <world/WorldComponentRegistration.h>

#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>

#include <cassert>

namespace
{
    void CarryGravity(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        if (!frame.GravityCarriedBy)
            return;
        const GravityFrame carried = CarriedGravityFrame(GravityFrameOf(world, entity), frame.Mapping.Rotation);
        [[maybe_unused]] const bool isCarried =
            SetGravityFrame(world, entity, UnitRotationOf(carried), *frame.GravityCarriedBy);
        assert(isCarried && "a rotation of length one is a frame, and the rule runs for who has one");
    }
}

void RegisterGravityFrameRelocation(World& world)
{
    SetRelocationRule<GravityFrame>(world, RelocationRuleKind::Maps, &CarryGravity);
}
