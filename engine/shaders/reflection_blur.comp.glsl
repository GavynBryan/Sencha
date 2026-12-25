#version 450
#extension GL_GOOGLE_include_directive : require

// One level of a room's picture, each texel as a surface of the level's roughness facing that way shows the
// room. docs/renderer/reflections.md, "The blur".

#include "specular_lobe.glsli"

layout(local_size_x = 8, local_size_y = 8) in;

layout(set = 0, binding = 0) uniform samplerCubeArray Picture;
layout(set = 0, binding = 1, rgba16f) uniform writeonly image2DArray Level;

layout(push_constant) uniform Push
{
    float Roughness;
} pushData;

const uint SAMPLES = 32u;
const float PI = 3.14159265;
const float GOLDEN_ANGLE = 2.39996323;

// The way out of the cube's middle through a point of a face, `across` in [-1, 1].
vec3 TowardCubeFace(uint face, vec2 across)
{
    switch (face)
    {
    case 0u: return vec3(1.0, -across.y, -across.x);
    case 1u: return vec3(-1.0, -across.y, across.x);
    case 2u: return vec3(across.x, 1.0, across.y);
    case 3u: return vec3(across.x, -1.0, -across.y);
    case 4u: return vec3(across.x, -across.y, 1.0);
    default: return vec3(-across.x, -across.y, -1.0);
    }
}

vec3 PictureToward(vec3 direction, float level)
{
    return textureLod(Picture, vec4(direction, 0.0), level).rgb;
}

// The picture as a surface looked at straight on shows it. Half vectors are picked as often as the highlight favours
// them, and each direction is read from the level whose texels cover the angle between it and its neighbours.
vec3 BlurredToward(vec3 facing, float exponent)
{
    vec3 tangent = normalize(cross(abs(facing.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), facing));
    vec3 bitangent = cross(facing, tangent);
    float texelsPerSteradian = 6.0 * float(textureSize(Picture, 0).x * textureSize(Picture, 0).x) / (4.0 * PI);

    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (uint i = 0u; i < SAMPLES; ++i)
    {
        float cosine = pow((float(i) + 0.5) / float(SAMPLES), 1.0 / (exponent + 2.0));
        float sine = sqrt(1.0 - cosine * cosine);
        float turn = float(i) * GOLDEN_ANGLE;
        vec3 halfway = facing * cosine + (tangent * cos(turn) + bitangent * sin(turn)) * sine;
        vec3 direction = 2.0 * cosine * halfway - facing;
        float cosineToFacing = dot(facing, direction);
        if (cosineToFacing <= 0.0)
            continue;

        float samplesPerSteradian = float(SAMPLES) * (exponent + 2.0) / (8.0 * PI) * pow(cosine, exponent);
        float level = 0.5 * log2(texelsPerSteradian / samplesPerSteradian);
        sum += PictureToward(direction, max(level, 0.0)) * cosineToFacing;
        weights += cosineToFacing;
    }
    return sum / weights;
}

void main()
{
    int extent = imageSize(Level).x;
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(texel, ivec2(extent))))
        return;
    uint face = gl_GlobalInvocationID.z;
    vec3 facing = normalize(TowardCubeFace(face, (vec2(texel) + 0.5) * 2.0 / float(extent) - 1.0));
    vec3 colour = pushData.Roughness == 0.0 ? PictureToward(facing, 0.0)
                                            : BlurredToward(facing, SpecularExponent(pushData.Roughness));
    imageStore(Level, ivec3(texel, face), vec4(colour, 1.0));
}
