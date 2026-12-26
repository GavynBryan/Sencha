#include <assets/cook/DirectLightBake.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <math/spatial/TriangleBvh.h>
#include <assets/static_mesh/MeshGeometry.h>

namespace
{
    float Clamp01(float value)
    {
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }
}

Vec3d EvaluateUnoccludedDirect(const Vec3d& worldPosition,
                               const Vec3d& worldNormal,
                               const BakeDirectLight& light,
                               const DirectLightBakeParams& params)
{
    const Vec3d none(0.0f, 0.0f, 0.0f);
    const float wrap = std::max(params.DiffuseWrap, 0.0f);
    const Vec3d toLight = light.Position - worldPosition;
    // Cull on squared distance so an out-of-range light costs no sqrt.
    const float distanceSquared = toLight.SqrMagnitude();
    if (distanceSquared >= light.Range * light.Range)
        return none;
    const float distance = std::sqrt(distanceSquared);
    const Vec3d lightDir = toLight / std::max(distance, 1e-4f);

    const float diffuse = Clamp01(
        (worldNormal.Dot(lightDir) + wrap) / (1.0f + wrap));
    if (diffuse <= 0.0f)
        return none;

    float cone = 1.0f;
    if (light.Kind == BakeLightKind::Spot)
    {
        const float coneCosine = (-lightDir).Dot(light.Direction);
        cone = Clamp01(coneCosine * light.ConeScale + light.ConeOffset);
        cone *= cone;
        if (cone <= 0.0f)
            return none;
    }

    // (d/r)^4 as two multiplies: std::pow with a runtime exponent lowers to
    // exp2(4*log2(x)), a transcendental pair in the innermost bake loop.
    const float rangeRatio = distance / std::max(light.Range, 1e-4f);
    const float ratioSquared = rangeRatio * rangeRatio;
    const float window = Clamp01(1.0f - ratioSquared * ratioSquared);
    const float attenuation =
        cone * (window * window) / (distance * distance + 1e-4f);
    if (attenuation <= 0.0f)
        return none;
    return light.Color * (light.Intensity * attenuation * diffuse);
}

bool IsZeroRadiance(const Vec3d& radiance)
{
    return radiance.X == 0.0f && radiance.Y == 0.0f && radiance.Z == 0.0f;
}

Vec3d EvaluateBakedDirectRadiance(const Vec3d& worldPosition,
                                  const Vec3d& worldNormal,
                                  std::span<const BakeDirectLight> lights,
                                  const TriangleBvh& occluders,
                                  const DirectLightBakeParams& params)
{
    const Vec3d rayOrigin = worldPosition + worldNormal * params.NormalOffset;

    Vec3d accum(0.0f, 0.0f, 0.0f);
    for (const BakeDirectLight& light : lights)
    {
        const Vec3d contribution =
            EvaluateUnoccludedDirect(worldPosition, worldNormal, light, params);
        if (IsZeroRadiance(contribution))
            continue;
        if (occluders.SegmentOccluded(rayOrigin, light.Position))
            continue;
        accum += contribution;
    }
    return accum;
}
