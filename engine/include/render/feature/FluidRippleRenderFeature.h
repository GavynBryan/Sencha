#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/vulkan/FluidRippleMapPass.h>

struct FluidRippleMap;

// Moves the waves on fluids and draws them into their map, before the views that sample it.
class FluidRippleRenderFeature final : public IRenderFeature
{
public:
    explicit FluidRippleRenderFeature(FluidRippleMap& map);

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    FluidRippleMap& Map;
    FluidRippleMapPass Pass;
    bool Ready = false;
};
