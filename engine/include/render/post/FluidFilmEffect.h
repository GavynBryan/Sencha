#pragma once

#include <math/Vec.h>
#include <render/post/PostEffectFrame.h>

#include <array>
#include <string_view>

// The scene-domain effect of a fluid running off the view, which eases an eye across a surface it
// is only ever drawn on one side of. Its weight is how much is left. FluidViewSystem holds it.
inline constexpr std::string_view kFluidFilmEffectName = "sencha.fluid_film";

// What its contribution carries. Docs: docs/renderer/post-effects.md.
struct FluidFilmEffectParams
{
    // Linear light.
    Vec3d Color = Vec3d::Zero();
    // How far it bends the picture, as a fraction of its height.
    float Bend = 0.0f;
    // How far down the picture it has cleared: none of it at 0, all of it at 1.
    float Cleared = 0.0f;

    [[nodiscard]] constexpr std::array<float, kPostEffectParamCount> ToParams() const
    {
        return { Color.X, Color.Y, Color.Z, Bend, Cleared };
    }
};
