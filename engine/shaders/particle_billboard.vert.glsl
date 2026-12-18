#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

// Corners from gl_VertexIndex as a strip; the record is ParticleRenderInstance, and
// binding 1 the same stream one record on (docs/renderer/particles.md, "The pass").

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 CameraRight;
    vec4 CameraUp;
    vec4 CameraPosition;
} Push;

layout(location = 0) in vec4 InPositionHalfSize;
// Square roots of premultiplied linear RGB, then coverage alpha.
layout(location = 1) in vec4 InColor;
layout(location = 2) in uint InEmissiveShape;
layout(location = 3) in uint InAxis;
layout(location = 4) in uint InAppearance;
layout(location = 5) in vec4 InNextPositionHalfSize;
layout(location = 6) in vec4 InNextColor;
layout(location = 7) in uint InNextEmissiveShape;
layout(location = 8) in uint InNextAxis;

layout(location = 0) out vec2 OutUv;
layout(location = 1) out vec4 OutColor;
layout(location = 2) flat out uint OutTexture;

const float kTau = 6.28318530718;
const uint kShapeAxial = 1u;
const uint kShapeAcross = 2u;
const uint kShapeRibbon = 3u;
const uint kRibbonEnds = 1u << 30;
// An axis this close to the line of sight has no side to turn to.
const float kEdgeOn = 1.0e-4;

vec3 OctahedralUnit(uint packed)
{
    const vec2 f = unpackSnorm2x16(packed);
    vec3 n = vec3(f, 1.0 - abs(f.x) - abs(f.y));
    const float fold = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -fold : fold;
    n.y += n.y >= 0.0 ? -fold : fold;
    return normalize(n);
}

vec2 Turned(vec2 corner, uint turn)
{
    const float angle = float(turn) * (kTau / 65536.0);
    const float c = cos(angle);
    const float s = sin(angle);
    return vec2(c * corner.x - s * corner.y, s * corner.x + c * corner.y);
}

// Across the camera's view of the strip's direction at a joint; a direction
// along the line of sight falls back to the camera's right.
vec3 RibbonSide(vec3 joint, uint axis)
{
    const vec3 toCamera = normalize(Push.CameraPosition.xyz - joint);
    const vec3 side = cross(OctahedralUnit(axis), toCamera);
    const float seen = length(side);
    return seen > kEdgeOn ? side / seen : Push.CameraRight.xyz;
}

// The segment from this joint (corner.y -1) to the next (+1), each end as wide
// as its joint; nothing from a joint that ends its strip.
void Ribbon(vec2 corner)
{
    const bool next = corner.y > 0.0;
    const vec4 joint = next ? InNextPositionHalfSize : InPositionHalfSize;
    const uint shape = next ? InNextEmissiveShape : InEmissiveShape;
    if ((InAppearance & kRibbonEnds) != 0u)
    {
        gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.CameraPosition.xyz, InPositionHalfSize.xyz);
        OutUv = vec2(0.0);
        OutColor = vec4(0.0);
        OutTexture = InAppearance & 0xFFFu;
        return;
    }
    const vec3 side = RibbonSide(joint.xyz, next ? InNextAxis : InAxis);
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.CameraPosition.xyz,
                                    joint.xyz + side * (corner.x * joint.w));
    const vec4 color = next ? InNextColor : InColor;
    OutUv = vec2(corner.x * 0.5 + 0.5, float(shape >> 16) / 65535.0);
    OutColor = vec4(color.rgb * color.rgb * unpackHalf2x16(shape & 0xFFFFu).x, color.a);
    OutTexture = InAppearance & 0xFFFu;
}

void main()
{
    const vec2 corner = vec2(float(gl_VertexIndex & 1) * 2.0 - 1.0, float((gl_VertexIndex >> 1) & 1) * 2.0 - 1.0);
    if (((InAppearance >> 28) & 3u) == kShapeRibbon)
    {
        Ribbon(corner);
        return;
    }
    const vec3 centre = InPositionHalfSize.xyz;
    const float halfSize = InPositionHalfSize.w;
    const uint high = InEmissiveShape >> 16;
    const uint shape = (InAppearance >> 28) & 3u;

    vec3 offset;
    if (shape == kShapeAxial)
    {
        // Long along the axis seen across the line of sight, so an axis pointed
        // at the camera foreshortens to a square.
        const vec3 toCamera = normalize(Push.CameraPosition.xyz - centre);
        const vec3 axis = OctahedralUnit(InAxis);
        const vec3 across = axis - toCamera * dot(axis, toCamera);
        const float seen = length(across);
        const vec3 along = seen > kEdgeOn ? across / seen : Push.CameraUp.xyz;
        const vec3 side = normalize(cross(along, toCamera));
        const float added = unpackHalf2x16(high).x * seen;
        offset = side * (corner.x * halfSize) + along * (corner.y * (halfSize + added));
    }
    else if (shape == kShapeAcross)
    {
        // An orthonormal basis about the axis (Duff et al. 2017), turned in its plane.
        const vec3 n = OctahedralUnit(InAxis);
        const float sign = n.z >= 0.0 ? 1.0 : -1.0;
        const float a = -1.0 / (sign + n.z);
        const float b = n.x * n.y * a;
        const vec3 tangent = vec3(1.0 + sign * n.x * n.x * a, sign * b, -sign * n.x);
        const vec3 bitangent = vec3(b, sign + n.y * n.y * a, -n.y);
        const vec2 turned = Turned(corner, high);
        offset = (tangent * turned.x + bitangent * turned.y) * halfSize;
    }
    else
    {
        const vec2 turned = Turned(corner, high);
        offset = (Push.CameraRight.xyz * turned.x + Push.CameraUp.xyz * turned.y) * halfSize;
    }
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.CameraPosition.xyz, centre + offset);

    const uint columns = ((InAppearance >> 12) & 0xFu) + 1u;
    const uint rows = ((InAppearance >> 16) & 0xFu) + 1u;
    const uint frame = (InAppearance >> 20) & 0xFFu;
    const vec2 cell = vec2(float(frame % columns), float((frame / columns) % rows));
    OutUv = (cell + vec2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5)) / vec2(float(columns), float(rows));
    OutColor = vec4(InColor.rgb * InColor.rgb * unpackHalf2x16(InEmissiveShape & 0xFFFFu).x, InColor.a);
    OutTexture = InAppearance & 0xFFFu;
}
