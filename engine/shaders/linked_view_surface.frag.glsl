#version 450
#extension GL_EXT_nonuniform_qualifier : require

// A linked view's image lines up with the screen it is composited onto, so the
// surface samples it where the fragment lands. With no view, the flat colour.

layout(set = 1, binding = 0) uniform sampler2D BindlessTextures[1024];

layout(push_constant) uniform SurfacePush
{
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
    vec2 InverseExtent;
    float ArithmeticMargin;
    float FixedPointMargin;
} Push;

layout(location = 0) flat in uint InTarget;
layout(location = 1) flat in vec4 InColor;
layout(location = 2) flat in vec3 InScreenLine;

layout(location = 0) out vec4 OutColor;

const uint kNoTarget = 0xFFFFFFFFu;

void main()
{
    const vec2 uv = gl_FragCoord.xy * Push.InverseExtent;
    if (dot(InScreenLine, vec3(uv * 2.0 - 1.0, 1.0)) >= 0.0)
        discard;
    if (InTarget == kNoTarget)
    {
        OutColor = vec4(InColor.rgb, 1.0);
        return;
    }
    OutColor = vec4(textureLod(BindlessTextures[nonuniformEXT(InTarget)], uv, 0.0).rgb, 1.0);
}
