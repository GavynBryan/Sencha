#include <render/ReflectedContent.h>

#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/Sphere.h>

namespace
{
[[nodiscard]] std::uint64_t HashLight(const ReflectedLight& reflected)
{
    // Which shadow slot a light holds changes nothing it lights.
    GpuLight light = reflected.Light.Light;
    light.ShadowIndex = UINT32_MAX;

    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, light);
    HashFnv1aValue(hash, reflected.HasHadItsShadow);
    HashFnv1aValue(hash, HashSpotShadowState(reflected.Light.SpotShadow, reflected.Light.ShadowTileSize));
    HashFnv1aValue(hash, HashPointShadowState(reflected.Light.PointShadow));
    return hash;
}

[[nodiscard]] std::uint64_t HashZone(const ReflectedZone& zone)
{
    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, zone.Id.Value);
    HashFnv1aValue(hash, zone.Bounds);
    return hash;
}

void HashProbeVolumes(std::uint64_t& hash, const RenderLightSet& settings)
{
    for (const GpuProbeVolume& volume : std::span(settings.ProbeVolumes).first(settings.ProbeVolumeCount))
        HashFnv1aValue(hash, volume);
}

void HashLightingSettings(std::uint64_t& hash, const RenderLightSet& settings)
{
    HashFnv1aValue(hash, settings.AmbientSky);
    HashFnv1aValue(hash, settings.AmbientGround);
    HashFnv1aValue(hash, settings.DiffuseWrap);
    HashFnv1aValue(hash, settings.MinAmbient);
    HashFnv1aValue(hash, settings.ShadowDarkness);
    HashFnv1aValue(hash, settings.ShadowSoftness);
    HashFnv1aValue(hash, settings.ShadowBiasConstant);
    HashFnv1aValue(hash, settings.ShadowBiasSlope);
    HashFnv1aValue(hash, settings.BakedDirectEnabled);
    HashFnv1aValue(hash, settings.BakedAoEnabled);
    HashFnv1aValue(hash, settings.SkyEnabled);
}
} // namespace

std::uint64_t HashReflectedContent(const Aabb3d& box, const Vec3d& capturePoint,
                                   const ReflectedSurroundings& surroundings)
{
    // Sums, so that the order the world is walked in does not count.
    std::uint64_t lights = 0;
    for (const ReflectedLight& reflected : surroundings.Lights)
        if (Sphere(reflected.Light.Position, reflected.Light.Range).Intersects(box))
            lights += HashLight(reflected);

    std::uint64_t zones = 0;
    const Sphere seen(capturePoint, kReflectionReach);
    for (const ReflectedZone& zone : surroundings.Zones)
        if (seen.Intersects(zone.Bounds))
            zones += HashZone(zone);

    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, box);
    HashFnv1aValue(hash, capturePoint);
    HashLightingSettings(hash, surroundings.Settings);
    HashProbeVolumes(hash, surroundings.Settings);
    HashFnv1aValue(hash, lights);
    HashFnv1aValue(hash, zones);
    return hash;
}
