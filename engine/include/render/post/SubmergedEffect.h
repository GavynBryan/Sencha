#pragma once

#include <math/Vec.h>
#include <render/post/PostEffectFrame.h>

#include <array>
#include <string_view>

// The scene-domain effect of looking from inside a fluid: what is seen fades into the fluid's
// colour with the distance through it, and sways. FluidViewSystem holds it while a view is in one.
inline constexpr std::string_view kSubmergedEffectName = "sencha.submerged";

// What its contribution carries. Docs: docs/renderer/post-effects.md.
struct SubmergedEffectParams
{
    // Linear light.
    Vec3d FogColor = Vec3d::Zero();
    // How fast what is seen is lost: exp(-FogDensity * d) is left at d metres of a colour the fluid
    // has none of, and more of the fluid's own.
    float FogDensity = 0.0f;
    // Unit, in view space.
    Vec3d Up = Vec3d::Up();
    // Metres from the eye up to the surface; past it nothing more is lost.
    float Depth = 0.0f;
    // How far the picture sways, as a fraction of its height.
    float Ripple = 0.0f;
    // What it sways by.
    float Seconds = 0.0f;

    [[nodiscard]] constexpr std::array<float, kPostEffectParamCount> ToParams() const
    {
        return { FogColor.X, FogColor.Y, FogColor.Z, FogDensity, Up.X, Up.Y, Up.Z, Depth, Ripple, Seconds };
    }
};
