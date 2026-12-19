#include <render/feature/FluidRippleRenderFeature.h>

#include <core/logging/LoggingProvider.h>

FluidRippleRenderFeature::FluidRippleRenderFeature(FluidRippleMap& map)
    : Map(map)
{
}

bool FluidRippleRenderFeature::Setup(const RenderFeatureServices& services)
{
    Ready = Pass.Setup(*services.Backend);
    if (!Ready && services.Logging != nullptr)
        services.Logging->GetLogger<FluidRippleRenderFeature>().Error(
            "The fluid ripple map's pipeline did not build; fluids show no rings");
    // A frame without rings is still the frame, so the feature stays.
    return true;
}

void FluidRippleRenderFeature::OnDraw(const RenderFrame& frame)
{
    if (Ready)
        Pass.Record(frame, Map);
}

void FluidRippleRenderFeature::Teardown()
{
    Pass.Teardown();
    Ready = false;
}
