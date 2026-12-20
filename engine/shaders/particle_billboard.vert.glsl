#version 450
#extension GL_GOOGLE_include_directive : require

#include "mesh_view.glsli"
#include "eye_relative_position.glsli"
#include "light_reach.glsli"

// Corners from gl_VertexIndex as a strip; the record is ParticleRenderInstance, and
// binding 1 the same stream one record on (docs/renderer/particles.md, "The pass").

layout(push_constant) uniform PushConstants {
    vec4 CameraRight;
    vec4 CameraUp;
} Push;

layout(location = 0) in vec4 InPositionHalfSize;
// Square roots of premultiplied linear RGB, then coverage alpha.
layout(location = 1) in vec4 InColor;
layout(location = 2) in uint InEmissiveShape;
layout(location = 3) in uint InAxisSoft;
layout(location = 4) in uint InAppearance;
layout(location = 5) in vec4 InNextPositionHalfSize;
layout(location = 6) in vec4 InNextColor;
layout(location = 7) in uint InNextEmissiveShape;
layout(location = 8) in uint InNextAxisSoft;

layout(location = 0) out vec2 OutUv;
layout(location = 1) out vec4 OutColor;
layout(location = 2) flat out uint OutTexture;
layout(location = 3) flat out float OutSoftMetres;

const float kTau = 6.28318530718;
const uint kShapeAxial = 1u;
const uint kShapeAcross = 2u;
const uint kShapeRibbon = 3u;
const uint kRibbonEnds = 1u << 30;
const uint kLit = 1u << 31;
const float kSoftStepMetres = 0.01;
// An axis this close to the line of sight has no side to turn to.
const float kEdgeOn = 1.0e-4;
// A corner stands at (1, 1).
const float kCornerToUnit = 0.70710678;

// The axis PackOctahedral (math/OctahedralVector.h) put in the low 24 bits.
vec3 OctahedralUnit(uint packed)
{
    const vec2 f = vec2(float(packed & 0xFFFu), float((packed >> 12) & 0xFFFu)) / 2047.0 - 1.0;
    vec3 n = vec3(f, 1.0 - abs(f.x) - abs(f.y));
    const float fold = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -fold : fold;
    n.y += n.y >= 0.0 ? -fold : fold;
    return normalize(n);
}

// A particle is a wisp, so light carries well round it, and what stands behind it shines through.
const float kLitWrap = 0.6;
const float kShineThrough = 0.35;

vec3 LightFrom(GpuLight light, vec3 corner, vec3 normal, vec3 fromEye)
{
    const vec3 toLight = light.PositionRange.xyz - corner;
    const float distanceToLight = length(toLight);
    const vec3 lightDirection = toLight / max(distanceToLight, 1e-4);
    const float behind = max(dot(fromEye, lightDirection), 0.0);
    const float behindSquared = behind * behind;
    const float taken = WrappedDiffuse(dot(normal, lightDirection), kLitWrap)
                      + kShineThrough * behindSquared * behindSquared;
    return light.ColorIntensity.rgb
         * (light.ColorIntensity.w * LightAttenuation(light, lightDirection, distanceToLight) * taken);
}

// The ambient hemisphere and every light, without shadows, at a corner.
vec3 LightAt(vec3 corner, vec3 normal, vec3 fromEye)
{
    vec3 light = max(mix(frame.AmbientGround.rgb, frame.AmbientSky.rgb, 0.5 + 0.5 * normal.y),
                     vec3(max(frame.MinAmbient, 0.0)));
    const uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight each = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(each, false);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(each, corner)
        light += LightFrom(each, corner, normal, fromEye);
    }
    const uint imageCount = min(frame.LightImageCount, MAX_LIGHT_IMAGES);
    for (uint i = 0u; i < imageCount; ++i)
    {
        GpuLightImage image = frame.LightImages[i];
        CONTINUE_UNLESS_LIGHT_LIVE(image.Light, false);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(image.Light, corner)
        if (LightImageReaches(image, corner))
            light += LightFrom(image.Light, corner, normal, fromEye);
    }
    return light;
}

// Rounded over a quad that faces the eye, so its sides take light as a puff's do. `outward` is from
// the quad's middle to the corner, at most 1 long.
vec3 RoundedNormal(vec3 outward, vec3 fromEye)
{
    return normalize(outward * 0.6 + vec3(0.0, 0.3, 0.0) - fromEye * 0.5);
}

// Where the corner is drawn and the colour it is drawn in; `color` is InColor's encoding.
void WriteCorner(vec3 corner, vec3 normal, vec4 color, uint emissiveShape)
{
    const vec3 eye = frame.ViewPositionTime.xyz;
    const float emissive = unpackHalf2x16(emissiveShape & 0xFFFFu).x;
    vec3 light = vec3(emissive);
    if ((InAppearance & kLit) != 0u)
        light = LightAt(corner, normal, normalize(corner - eye)) + max(emissive - 1.0, 0.0);
    gl_Position = WorldClipPosition(frame.EyeRelativeViewProjection, eye, corner);
    OutColor = vec4(color.rgb * color.rgb * light, color.a);
    OutTexture = InAppearance & 0xFFFu;
    OutSoftMetres = float(InAxisSoft >> 24) * kSoftStepMetres;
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
    const vec3 toCamera = normalize(frame.ViewPositionTime.xyz - joint);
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
    OutUv = vec2(corner.x * 0.5 + 0.5, float(shape >> 16) / 65535.0);
    if ((InAppearance & kRibbonEnds) != 0u)
    {
        // Every corner at one point, so it covers nothing.
        WriteCorner(InPositionHalfSize.xyz, vec3(0.0, 1.0, 0.0), vec4(0.0), shape);
        return;
    }
    const vec3 side = RibbonSide(joint.xyz, next ? InNextAxisSoft : InAxisSoft) * corner.x;
    const vec3 fromEye = normalize(joint.xyz - frame.ViewPositionTime.xyz);
    WriteCorner(joint.xyz + side * joint.w, RoundedNormal(side, fromEye), next ? InNextColor : InColor, shape);
}

void Quad(vec2 corner, uint shape)
{
    const vec3 centre = InPositionHalfSize.xyz;
    const float halfSize = InPositionHalfSize.w;
    const uint high = InEmissiveShape >> 16;
    const vec3 toCamera = normalize(frame.ViewPositionTime.xyz - centre);

    vec3 offset;
    vec3 normal;
    if (shape == kShapeAxial)
    {
        // Long along the axis seen across the line of sight, so an axis pointed
        // at the camera foreshortens to a square.
        const vec3 axis = OctahedralUnit(InAxisSoft);
        const vec3 across = axis - toCamera * dot(axis, toCamera);
        const float seen = length(across);
        const vec3 along = seen > kEdgeOn ? across / seen : Push.CameraUp.xyz;
        const vec3 side = normalize(cross(along, toCamera));
        const float added = unpackHalf2x16(high).x * seen;
        offset = side * (corner.x * halfSize) + along * (corner.y * (halfSize + added));
        normal = RoundedNormal((side * corner.x + along * corner.y) * kCornerToUnit, -toCamera);
    }
    else if (shape == kShapeAcross)
    {
        // An orthonormal basis about the axis (Duff et al. 2017), turned in its plane.
        const vec3 n = OctahedralUnit(InAxisSoft);
        const float sign = n.z >= 0.0 ? 1.0 : -1.0;
        const float a = -1.0 / (sign + n.z);
        const float b = n.x * n.y * a;
        const vec3 tangent = vec3(1.0 + sign * n.x * n.x * a, sign * b, -sign * n.x);
        const vec3 bitangent = vec3(b, sign + n.y * n.y * a, -n.y);
        const vec2 turned = Turned(corner, high);
        offset = (tangent * turned.x + bitangent * turned.y) * halfSize;
        normal = n;
    }
    else
    {
        const vec2 turned = Turned(corner, high);
        const vec3 outward = Push.CameraRight.xyz * turned.x + Push.CameraUp.xyz * turned.y;
        offset = outward * halfSize;
        normal = RoundedNormal(outward * kCornerToUnit, -toCamera);
    }
    WriteCorner(centre + offset, normal, InColor, InEmissiveShape);

    const uint columns = ((InAppearance >> 12) & 0xFu) + 1u;
    const uint rows = ((InAppearance >> 16) & 0xFu) + 1u;
    const uint shown = (InAppearance >> 20) & 0xFFu;
    const vec2 cell = vec2(float(shown % columns), float((shown / columns) % rows));
    OutUv = (cell + vec2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5)) / vec2(float(columns), float(rows));
}

void main()
{
    const vec2 corner = vec2(float(gl_VertexIndex & 1) * 2.0 - 1.0, float((gl_VertexIndex >> 1) & 1) * 2.0 - 1.0);
    const uint shape = (InAppearance >> 28) & 3u;
    if (shape == kShapeRibbon)
        Ribbon(corner);
    else
        Quad(corner, shape);
}
