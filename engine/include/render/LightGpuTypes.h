#pragma once

#include <math/Angle.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Sphere.h>
#include <math/geometry/3d/Transform3d.h>
#include <math/spatial/GridTransform3d.h>
#include <render/CameraProjection.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

enum class GpuLightType : std::uint32_t
{
    Point = 0,
    Spot = 1,
    Directional = 2,
};

// High bit of GpuLight::Type, set when the light's direct diffuse is baked
// into zone lightmaps (LightBakeContribution::Direct). The light stays in the
// forward set so movable and uncharted receivers get it live; a receiver that
// owns a chart skips it in-shader, because its copy is already in the atlas.
// The low bits remain the GpuLightType value.
inline constexpr std::uint32_t kGpuLightBakedBit = 0x80000000u;
inline constexpr std::uint32_t kGpuLightTypeMask = ~kGpuLightBakedBit;

struct GpuLight
{
    Vec4 PositionRange;
    Vec4 DirectionCone;
    Vec4 ColorIntensity;
    std::uint32_t Type = 0;
    std::uint32_t ShadowIndex = UINT32_MAX;
    float ConeScale = 0.0f;
    float ConeOffset = 0.0f;
};

static_assert(sizeof(GpuLight) == 64);

inline constexpr std::uint32_t kMaxForwardLights = 64;
inline constexpr std::uint32_t kMaxLightImages = 8;
inline constexpr std::uint32_t kMaxSpotShadows = 8;
inline constexpr std::uint32_t kMaxPointShadows = 4;
inline constexpr std::uint32_t kPointShadowFaceCount = 6;
inline constexpr std::uint32_t kPointShadowFaceExtent = 512;
inline constexpr std::uint32_t kSpotShadowMinTileExtent = 256;
inline constexpr std::uint32_t kMaxActiveProbeVolumes = 8;
inline constexpr std::uint32_t kProbeVolumeChannelCount = 3;
inline constexpr std::uint32_t kMaxReflectionCubes = 8;
inline constexpr std::uint32_t kReflectionCubeFaces = 6;
inline constexpr std::uint32_t kReflectionCubeExtent = 128;
// Level 0 is as sharp as the picture, and the last is blurred for the roughest surface: at 2 texels a side it still
// tells one end of a face from the other.
inline constexpr std::uint32_t kReflectionCubeLevels = 7;
static_assert(kReflectionCubeExtent >> (kReflectionCubeLevels - 1) == 2);

// A light carried through a link, with the far aperture measured from where the light then
// stands: docs/renderer/linked-lights.md, "The record".
struct GpuLightImage
{
    GpuLight Light;
    // The aperture's normal, and how far behind its plane the light stands.
    Vec4 NormalDepth;
    // Its right and up axes over the half extents light must pass within, and where the light
    // stands along each.
    Vec4 Across;
    Vec4 Up;

    [[nodiscard]] Vec<3> Position() const
    {
        return Vec<3>(Light.PositionRange.X, Light.PositionRange.Y, Light.PositionRange.Z);
    }
    [[nodiscard]] float Range() const { return Light.PositionRange.W; }
    [[nodiscard]] Vec<3> ApertureNormal() const { return Vec<3>(NormalDepth.X, NormalDepth.Y, NormalDepth.Z); }
    [[nodiscard]] float DepthBehindAperture() const { return NormalDepth.W; }
};

static_assert(sizeof(GpuLightImage) == 112);

// None when the light does not stand behind the aperture, or no light can pass inside its rim.
[[nodiscard]] inline std::optional<GpuLightImage> MakeGpuLightImage(
    const GpuLight& carried, const ApertureFrame& aperture)
{
    const Vec<3> light(carried.PositionRange.X, carried.PositionRange.Y, carried.PositionRange.Z);
    const float depth = -ApertureSignedDistance(aperture, light);
    const float across = aperture.HalfExtents.X - ApertureTolerance::TransmissionInset;
    const float up = aperture.HalfExtents.Y - ApertureTolerance::TransmissionInset;
    if (!(depth > 0.0f) || !(across > 0.0f) || !(up > 0.0f))
        return std::nullopt;
    const Vec2d at = ApertureCoordinates(aperture, light);
    const Vec<3> acrossAxis = aperture.Right / across;
    const Vec<3> upAxis = aperture.Up / up;
    return GpuLightImage{
        .Light = carried,
        .NormalDepth = Vec4(aperture.Normal.X, aperture.Normal.Y, aperture.Normal.Z, depth),
        .Across = Vec4(acrossAxis.X, acrossAxis.Y, acrossAxis.Z, at.X / across),
        .Up = Vec4(upAxis.X, upAxis.Y, upAxis.Z, at.Y / up),
    };
}

// Whether the straight path from a surface to the light passes the far aperture from its
// front. The CPU twin of LightImageReaches in lighting.glsli.
[[nodiscard]] inline bool LightImageReaches(const GpuLightImage& image, const Vec<3>& worldPosition)
{
    const auto along = [](const Vec4& axis, const Vec<3>& offset) {
        return axis.X * offset.X + axis.Y * offset.Y + axis.Z * offset.Z;
    };
    const Vec4& light = image.Light.PositionRange;
    const Vec<3> fromLight = worldPosition - Vec<3>(light.X, light.Y, light.Z);
    const float forward = along(image.NormalDepth, fromLight);
    if (forward < image.NormalDepth.W)
        return false;
    const float atPlane = image.NormalDepth.W / forward;
    return std::abs(along(image.Across, fromLight) * atPlane + image.Across.W) <= 1.0f
        && std::abs(along(image.Up, fromLight) * atPlane + image.Up.W) <= 1.0f;
}

struct GpuProbeVolume
{
    Vec4 ScaleChannelBase;
    Vec4 Bias;
    Vec4 UvwMin;
    Vec4 UvwMax;
};

static_assert(sizeof(GpuProbeVolume) == 64);

// Metres a volume covers past its lattice or its box: more than a pixel's position is rounded by, so a
// surface lying on the edge is inside. docs/renderer/baked-lighting.md says how far out that holds.
inline constexpr float kVolumeEdgeMargin = 0.01f;

inline GpuProbeVolume MakeGpuProbeVolume(const GridTransform3d& grid, std::uint32_t slot)
{
    const Vec<3> dims(static_cast<float>(grid.DimsX),
                      static_cast<float>(grid.DimsY),
                      static_cast<float>(grid.DimsZ));
    const Vec<3> scale(1.0f / (grid.CellSize * dims.X),
                       1.0f / (grid.CellSize * dims.Y),
                       1.0f / (grid.CellSize * dims.Z));
    const Vec<3> bias(0.5f / dims.X - grid.Origin.X * scale.X,
                      0.5f / dims.Y - grid.Origin.Y * scale.Y,
                      0.5f / dims.Z - grid.Origin.Z * scale.Z);
    const Vec<3> margin = scale * kVolumeEdgeMargin;

    GpuProbeVolume volume;
    volume.ScaleChannelBase = Vec4(scale.X, scale.Y, scale.Z,
        static_cast<float>(slot * kProbeVolumeChannelCount));
    volume.Bias = Vec4(bias.X, bias.Y, bias.Z, 0.0f);
    volume.UvwMin = Vec4(
        0.5f / dims.X - margin.X, 0.5f / dims.Y - margin.Y,
        0.5f / dims.Z - margin.Z, 0.0f);
    volume.UvwMax = Vec4(
        (dims.X - 0.5f) / dims.X + margin.X, (dims.Y - 0.5f) / dims.Y + margin.Y,
        (dims.Z - 0.5f) / dims.Z + margin.Z, 0.0f);
    return volume;
}

// A box of a room and the cube that pictures it. Of several that hold a point the first counts.
struct GpuReflectionVolume
{
    Vec4 BoxMinSlot;
    Vec4 BoxMaxWeight;
    Vec4 CapturePoint;
};

static_assert(sizeof(GpuReflectionVolume) == 48);

[[nodiscard]] inline GpuReflectionVolume MakeGpuReflectionVolume(const Aabb3d& box, const Vec3d& capturePoint,
                                                                 std::uint32_t slot, float weight)
{
    const Vec3d margin(kVolumeEdgeMargin, kVolumeEdgeMargin, kVolumeEdgeMargin);
    const Vec3d least = box.Min - margin;
    const Vec3d most = box.Max + margin;
    return GpuReflectionVolume{
        .BoxMinSlot = Vec4(least.X, least.Y, least.Z, static_cast<float>(slot)),
        .BoxMaxWeight = Vec4(most.X, most.Y, most.Z, weight),
        .CapturePoint = Vec4(capturePoint.X, capturePoint.Y, capturePoint.Z, 0.0f),
    };
}

inline constexpr std::uint32_t kSpotShadowAtlasExtent = 2048;
inline constexpr std::uint32_t kSpotShadowTileExtent = 512;
inline constexpr std::uint32_t kSpotShadowGuardTexels = 8;
inline constexpr std::uint32_t kSpotShadowInnerExtent =
    kSpotShadowTileExtent - 2u * kSpotShadowGuardTexels;
inline constexpr float kSpotShadowSoftnessMinTexels = 0.5f;
inline constexpr float kSpotShadowSoftnessMaxTexels = 4.0f;
inline constexpr std::uint32_t kSpotShadowFilterReachTexels = 7;
static_assert(kSpotShadowFilterReachTexels < kSpotShadowGuardTexels);
static_assert(kSpotShadowAtlasExtent % kSpotShadowTileExtent == 0);

struct SpotShadowView
{
    Mat4 ViewProjection = Mat4::Identity();
    Vec4 AtlasScaleBias;
    Vec4 SamplingParams;
    std::uint32_t LightIndex = UINT32_MAX;
};

struct PointShadowView
{
    Vec4 PositionFar;
    Vec4 Params;
    std::uint32_t LightIndex = UINT32_MAX;
};

[[nodiscard]] inline float LightShadowNearPlane(float range)
{
    return std::max(0.05f, range * 0.02f);
}

[[nodiscard]] inline float ShadowFilterTexels(float lightSoftness, float globalSoftness)
{
    return std::clamp(lightSoftness * globalSoftness, kSpotShadowSoftnessMinTexels, kSpotShadowSoftnessMaxTexels);
}

// How far from its place in the map a surface's filter reads, in texels.
[[nodiscard]] inline float SpotShadowFilterReach(float filterTexels)
{
    return 1.5f * filterTexels + 1.0f;
}

[[nodiscard]] inline Mat4 MakeSpotShadowProjection(
    float outerAngleDegrees, float nearPlane, float farPlane)
{
    const float fov = ToRadians(std::clamp(outerAngleDegrees * 2.0f, 0.02f, 179.8f));
    return MakeVulkanPerspective(fov, 1.0f, nearPlane, farPlane);
}

[[nodiscard]] inline SpotShadowView MakeSpotShadowView(
    const Transform3f& worldTransform,
    const SpotLightComponent& light,
    float globalSoftness)
{
    const float outerAngle = ToRadians(std::clamp(light.OuterAngleDegrees, 0.01f, 89.9f));
    const float nearPlane = LightShadowNearPlane(light.Range);
    const Transform3f lightTransform(
        worldTransform.Position, worldTransform.Rotation,
        Vec3d(1.0f, 1.0f, 1.0f));
    const Mat4 view = lightTransform.ToMat4().AffineInverse();
    const Mat4 projection = MakeSpotShadowProjection(
        light.OuterAngleDegrees, nearPlane, light.Range);

    SpotShadowView shadow;
    shadow.ViewProjection = projection * view;
    const float texelWorldSize = 2.0f * light.Range * std::tan(outerAngle)
        / static_cast<float>(kSpotShadowInnerExtent);
    const float softness = ShadowFilterTexels(light.ShadowSoftness, globalSoftness);
    shadow.SamplingParams = Vec4(
        texelWorldSize, softness, std::max(light.ShadowBiasScale, 0.0f), 0.0f);
    return shadow;
}

[[nodiscard]] inline PointShadowView MakePointShadowView(
    const Vec<3>& worldPosition,
    const PointLightComponent& light,
    float globalSoftness)
{
    const float nearPlane = LightShadowNearPlane(light.Range);
    const float softness = ShadowFilterTexels(light.ShadowSoftness, globalSoftness);
    PointShadowView shadow;
    shadow.PositionFar = Vec4(
        worldPosition.X, worldPosition.Y, worldPosition.Z, light.Range);
    shadow.Params = Vec4(
        nearPlane, softness, std::max(light.ShadowBiasScale, 0.0f), 0.0f);
    return shadow;
}

[[nodiscard]] inline Mat4 MakePointShadowFaceViewProjection(
    const Vec<3>& lightPosition,
    std::uint32_t face,
    float nearPlane,
    float farPlane)
{
    static constexpr float bases[kPointShadowFaceCount][9] = {
        {  0, 0, -1,  0, -1, 0,   1, 0, 0 },
        {  0, 0,  1,  0, -1, 0,  -1, 0, 0 },
        {  1, 0,  0,  0,  0, 1,   0, 1, 0 },
        {  1, 0,  0,  0,  0,-1,   0,-1, 0 },
        {  1, 0,  0,  0, -1, 0,   0, 0, 1 },
        { -1, 0,  0,  0, -1, 0,   0, 0,-1 },
    };
    const float* basis = bases[face];
    Mat4 view;
    for (int axis = 0; axis < 3; ++axis)
    {
        view[0][axis] = basis[axis];
        view[1][axis] = basis[3 + axis];
        view[2][axis] = -basis[6 + axis];
    }
    const float position[3] = {
        lightPosition.X, lightPosition.Y, lightPosition.Z };
    for (int row = 0; row < 3; ++row)
        view[row][3] = -(view[row][0] * position[0]
                       + view[row][1] * position[1]
                       + view[row][2] * position[2]);
    view[3][3] = 1.0f;

    Mat4 projection = MakePerspectiveDepthRows(nearPlane, farPlane);
    projection[0][0] = 1.0f;
    projection[1][1] = 1.0f;
    return projection * view;
}

[[nodiscard]] inline float LightImportanceScore(
    const Vec<3>& lightPosition, float range, float intensity,
    const Vec<3>& viewOrigin)
{
    const float distance = Vec<3>::Distance(lightPosition, viewOrigin);
    const float reach = std::clamp(
        range / std::max(distance, 1.0e-4f), 0.0f, 1.0f);
    return intensity * reach * reach;
}

[[nodiscard]] inline Sphere MakeSpotBoundingSphere(
    const Vec<3>& position, const Vec<3>& direction,
    float range, float outerAngleDegrees)
{
    const float angle = ToRadians(std::clamp(outerAngleDegrees, 0.01f, 89.9f));
    const float halfRange = range * 0.5f;
    const float coneRadius = range * std::tan(angle);
    const float radius = std::sqrt(halfRange * halfRange + coneRadius * coneRadius);
    return Sphere(position + direction * halfRange, radius);
}

[[nodiscard]] inline GpuLight MakePointGpuLight(
    const Vec<3>& worldPosition, const PointLightComponent& light)
{
    GpuLight result;
    result.PositionRange = Vec4(
        worldPosition.X, worldPosition.Y, worldPosition.Z, light.Range);
    result.DirectionCone = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    result.ColorIntensity = Vec4(
        light.Color.X, light.Color.Y, light.Color.Z, light.Intensity);
    result.Type = static_cast<std::uint32_t>(GpuLightType::Point)
        | (light.BakeContribution == LightBakeContribution::Direct
               ? kGpuLightBakedBit : 0u);
    return result;
}

[[nodiscard]] inline GpuLight MakeSpotGpuLight(
    const Vec<3>& worldPosition, const Vec<3>& worldDirection,
    const SpotLightComponent& light)
{
    const float outer = std::clamp(light.OuterAngleDegrees, 0.01f, 89.9f);
    const float inner = std::clamp(light.InnerAngleDegrees, 0.0f, outer);
    const float cosInner = std::cos(ToRadians(inner));
    const float cosOuter = std::cos(ToRadians(outer));
    const float scale = 1.0f / std::max(cosInner - cosOuter, 1.0e-4f);

    GpuLight result;
    result.PositionRange = Vec4(
        worldPosition.X, worldPosition.Y, worldPosition.Z, light.Range);
    result.DirectionCone = Vec4(
        worldDirection.X, worldDirection.Y, worldDirection.Z, cosOuter);
    result.ColorIntensity = Vec4(
        light.Color.X, light.Color.Y, light.Color.Z, light.Intensity);
    result.Type = static_cast<std::uint32_t>(GpuLightType::Spot)
        | (light.BakeContribution == LightBakeContribution::Direct
               ? kGpuLightBakedBit : 0u);
    result.ConeScale = scale;
    result.ConeOffset = -cosOuter * scale;
    return result;
}
