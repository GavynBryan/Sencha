#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "mesh_view.glsli"

// Premultiplied output for (ONE, ONE_MINUS_SRC_ALPHA): an additive particle
// arrives with zero alpha and only adds. Textures are straight alpha, so their
// colour is weighted by their own alpha here.

layout(set = 1, binding = 0) uniform sampler2D BindlessTextures[1024];

#include "scene_depth.glsli"

layout(location = 0) in vec2 InUv;
layout(location = 1) in vec4 InColor;
layout(location = 2) flat in uint InTexture;
layout(location = 3) flat in float InSoftMetres;

layout(location = 0) out vec4 OutColor;

const uint kNoTexture = 0xFFFu;

void main()
{
    vec4 texel = vec4(1.0);
    if (InTexture != kNoTexture)
        texel = texture(BindlessTextures[nonuniformEXT(InTexture)], InUv);
    float shown = 1.0;
    if (InSoftMetres > 0.0)
        shown = min(ViewMetresToSceneAt(gl_FragCoord.xy) / InSoftMetres, 1.0);
    OutColor = vec4(InColor.rgb * texel.rgb * texel.a, InColor.a * texel.a) * shown;
}
