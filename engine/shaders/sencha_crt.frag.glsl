#version 450

#include "post_effect.glsli"

// A cathode-ray screen over the finished frame, in one pass with no history. The
// weight scales every strength, so weight 0 is the frame untouched. The params are
// laid out by CrtEffectParams (render/post/CrtEffect.h).

const float kTwoPi = 6.28318530718;

// sin(x)/x: what a box one pixel wide leaves of a cosine it averages over.
float Sinc(float x)
{
    return x < 1e-4 ? 1.0 : sin(x) / x;
}

void main()
{
    float weight = clamp(post.weight, 0.0, 1.0);
    float curvature = post.params[0].x * weight;
    float cornerRadius = post.params[0].y * weight;
    float vignette = post.params[0].z * weight;
    float lineCount = post.params[0].w;
    float scanlineStrength = post.params[1].x * weight;
    float maskStrength = post.params[1].y * weight;
    float maskPitchPixels = max(post.params[1].z, 2.0);
    float blurTexels = post.params[1].w * weight;
    float gain = mix(1.0, post.params[2].x, weight);
    float sourceLines = post.params[2].y;

    // The glass bulges: edge midpoints stay put and the corners pull in.
    vec2 centred = vUv * 2.0 - 1.0;
    vec2 bent = centred * (1.0 + curvature * centred.yx * centred.yx);
    vec2 uv = bent * 0.5 + 0.5;

    vec2 beyondCorner = abs(bent) - (1.0 - cornerRadius);
    float outside = length(max(beyondCorner, 0.0)) + min(max(beyondCorner.x, beyondCorner.y), 0.0) - cornerRadius;
    float coverage = clamp(0.5 - outside / max(fwidth(outside), 1e-6), 0.0, 1.0);

    // A low-resolution signal: each row of it is read at its centre, and the smear
    // is measured in its columns.
    float columnWidth = post.texelSize.x;
    float beamRow = uv.y;
    if (sourceLines > 0.0)
    {
        uv.y = (floor(uv.y * sourceLines) + 0.5) / sourceLines;
        columnWidth = post.texelSize.x / (post.texelSize.y * sourceLines);
    }
    vec2 tap = vec2(blurTexels * columnWidth, 0.0);
    vec3 colour = SampleScene(uv).rgb * 0.5 + (SampleScene(uv - tap).rgb + SampleScene(uv + tap).rgb) * 0.25;

    // A raised-cosine-squared beam, averaged over the pixel in closed form so lines
    // too fine to resolve fade to their mean rather than beat into moire. A bright
    // beam spreads, so it leaves a shallower gap. A beam peaks on the centre of its row.
    if (lineCount > 0.0)
    {
        float line = beamRow * lineCount - 0.5;
        float pixelInLines = min(fwidth(line), 1.0);
        float beam = 0.375 + 0.5 * cos(kTwoPi * line) * Sinc(0.5 * kTwoPi * pixelInLines)
            + 0.125 * cos(2.0 * kTwoPi * line) * Sinc(kTwoPi * pixelInLines);
        float luma = clamp(dot(colour, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
        colour *= 1.0 - scanlineStrength * (1.0 - 0.5 * luma) * (1.0 - beam);
    }

    // Vertical phosphor stripes on the target's own pixels, one colour peaking per third.
    float stripe = (gl_FragCoord.x - 0.5) / maskPitchPixels;
    vec3 phosphor = 0.5 + 0.5 * cos(kTwoPi * (stripe - vec3(0.0, 1.0, 2.0) / 3.0));
    colour *= 1.0 - maskStrength * (1.0 - phosphor);

    colour *= 1.0 - vignette * smoothstep(0.5, 2.0, dot(bent, bent));
    outColor = vec4(colour * gain * coverage, 1.0);
}
