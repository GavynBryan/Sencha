#version 450
#extension GL_EXT_nonuniform_qualifier : require

// Lit by the ambient hemisphere alone, as the forward path's ambient term is,
// with emissive above 1 adding its colour as glow. Opaque.

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
    vec4 AmbientSky;
    vec4 AmbientGround;
} Push;

layout(set = 1, binding = 0) uniform sampler2D BindlessTextures[1024];

layout(location = 0) in vec3 InNormal;
layout(location = 1) in vec2 InUv;
layout(location = 2) in vec3 InColor;
layout(location = 3) flat in float InEmissive;
layout(location = 4) flat in uint InTexture;

layout(location = 0) out vec4 OutColor;

const uint kNoTexture = 0xFFFu;

void main()
{
    vec3 base = InColor;
    if (InTexture != kNoTexture)
        base *= texture(BindlessTextures[nonuniformEXT(InTexture)], InUv).rgb;
    const float hemi = 0.5 + 0.5 * normalize(InNormal).y;
    const vec3 ambient = max(mix(Push.AmbientGround.rgb, Push.AmbientSky.rgb, hemi), vec3(max(Push.AmbientGround.w, 0.0)));
    OutColor = vec4(base * (ambient + max(InEmissive - 1.0, 0.0)), 1.0);
}
