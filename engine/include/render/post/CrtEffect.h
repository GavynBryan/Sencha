#pragma once

#include <render/post/PostEffectFrame.h>

#include <array>
#include <string_view>

// The screen-domain effect the engine ships. The player turns it on through the
// settings RegisterCrtEffectCVars registers, or a game holds a contribution to it
// itself; the contribution's weight scales every strength below.
inline constexpr std::string_view kCrtEffectName = "sencha.crt";

// The look of "sencha.crt" at weight 1, as the params its contribution carries.
// Docs: docs/renderer/post-effects.md.
struct CrtEffectParams
{
    // How far the corners pull in, as a fraction of the half extent.
    float Curvature = 0.04f;
    // Of the rounded corners, in half extents.
    float CornerRadius = 0.04f;
    // How much darker the corners are than the centre.
    float Vignette = 0.3f;
    // Scanlines over the screen's height.
    float LineCount = 360.0f;
    // How dark the gap between two scanlines is, 1 being black under a dim beam.
    float ScanlineStrength = 0.55f;
    // How dark a phosphor stripe's neighbours' colours are in it.
    float MaskStrength = 0.3f;
    // One red, green and blue triad, in target pixels; at least 2.
    float MaskPitchPixels = 3.0f;
    // Horizontal smear, in texels to each side.
    float BlurTexels = 0.75f;
    // Brightness given back for what the scanlines and the mask take.
    float Gain = 1.6f;
    // Rows the picture is sampled at, with columns to match, for the look of a
    // low-resolution signal; set LineCount to the same. 0 samples the frame as drawn.
    float SourceLines = 0.0f;

    [[nodiscard]] constexpr std::array<float, kPostEffectParamCount> ToParams() const
    {
        return { Curvature,        CornerRadius, Vignette,        LineCount,
                 ScanlineStrength, MaskStrength, MaskPitchPixels, BlurTexels,
                 Gain,             SourceLines };
    }
};
