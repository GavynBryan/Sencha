#include <camera/CameraComponentRegistration.h>

#include <world/relocation/RelocationRules.h>

namespace
{
// What it kept the eye off is not where the camera has come to.
void ForgetBoundary(CameraClearance& clearance, const RelocationFrame&)
{
    clearance = CameraClearance{};
}
} // namespace

void RegisterCameraRelocation(World& world)
{
    SetRelocationRule<CameraClearance>(world, RelocationRuleKind::Maps, &RelocateValue<CameraClearance, &ForgetBoundary>);
}
