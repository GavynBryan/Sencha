#version 450

// What is left of a fluid on the view, running off it downwards; its params are
// FluidFilmEffectParams::ToParams.

#include "post_effect.glsli"

// The most of the picture the film hides.
const float kTint = 0.6;
// How much of the picture's height the film thins out over, and how unevenly its edge runs.
const float kEdge = 0.35;
const float kStreak = 0.12;

// Runs of fluid side by side, from -1 to 1 across the picture.
float Streaks(float across)
{
    return 0.5 * (sin(across * 31.0) + sin(across * 73.0 + 1.7));
}

void main()
{
    float across = vUv.x * post.texelSize.y / post.texelSize.x;
    float streaks = Streaks(across);
    float clearedTo = mix(-kEdge - kStreak, 1.0 + kStreak, post.params[1].x);
    float film = post.weight * smoothstep(clearedTo, clearedTo + kEdge, vUv.y + kStreak * streaks);

    vec2 bent = vec2(cos(across * 31.0), streaks) * post.params[0].w * film;
    vec4 scene = SampleScene(clamp(vUv + bent, vec2(0.0), vec2(1.0)));
    outColor = vec4(mix(scene.rgb, post.params[0].rgb, kTint * film), scene.a);
}
