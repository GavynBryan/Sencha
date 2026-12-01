#include <assets/cook/LinkedLightTransport.h>

#include <core/hash/ContentHash.h>
#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>
#include <cmath>

namespace
{
    Aabb3d ApertureBounds(const ApertureFrame& aperture)
    {
        const Vec3d right = aperture.Right * aperture.HalfExtents.X;
        const Vec3d up = aperture.Up * aperture.HalfExtents.Y;
        Aabb3d bounds = Aabb3d::Empty();
        for (const float u : { -1.0f, 1.0f })
            for (const float v : { -1.0f, 1.0f })
                bounds.ExpandToInclude(aperture.Origin + right * u + up * v);
        return bounds;
    }

    Aabb3d GrownBy(const Aabb3d& box, float distance)
    {
        return Aabb3d::FromMinMax(box.Min - Vec3d(distance, distance, distance),
                                  box.Max + Vec3d(distance, distance, distance));
    }

    float LongestRange(std::span<const BakeDirectLight> lights)
    {
        float longest = 0.0f;
        for (const BakeDirectLight& light : lights)
            longest = std::max(longest, light.Range);
        return longest;
    }

    // A source segment of a carried Direct path runs from the rectangle to the
    // light, so it stays in their box.
    Aabb3d LightmapRegion(const LinkedBakeHalo& halo)
    {
        Aabb3d region = ApertureBounds(halo.Source);
        for (const BakeDirectLight& light : halo.DirectLights)
            region.ExpandToInclude(light.Position);
        return region;
    }

    // A continued ray stays in the reach box; its bounce segments run from
    // there to a light.
    Aabb3d ProbeRegion(const LinkedBakeHalo& halo)
    {
        if (!halo.FeedsProbes)
            return Aabb3d::Empty();
        Aabb3d region = halo.ProbeReach;
        for (const BakeDirectLight& light : halo.BounceLights)
            region.ExpandToInclude(light.Position);
        return region;
    }

    bool TouchesRegion(const BakeTriangle& triangle, const Aabb3d& region)
    {
        Aabb3d bounds = Aabb3d::Empty();
        bounds.ExpandToInclude(triangle.V0);
        bounds.ExpandToInclude(triangle.V1);
        bounds.ExpandToInclude(triangle.V2);
        return region.IsValid() && region.Intersects(bounds);
    }

    std::uint64_t HashTriangles(std::span<const BakeTriangle> triangles)
    {
        return HashBytes64(std::as_bytes(triangles));
    }

    bool SphereTouchesBox(const Vec3d& centre, float radius, const Aabb3d& box)
    {
        const Vec3d nearest(std::clamp(centre.X, box.Min.X, box.Max.X),
                            std::clamp(centre.Y, box.Min.Y, box.Max.Y),
                            std::clamp(centre.Z, box.Min.Z, box.Max.Z));
        return (nearest - centre).SqrMagnitude() < radius * radius;
    }

    // The cone factor is positive where the cosine to the axis exceeds this.
    float SpotOuterCosine(const BakeDirectLight& light)
    {
        return light.ConeScale > 0.0f ? -light.ConeOffset / light.ConeScale : -1.0f;
    }

    bool SpotConeReachesSphere(const BakeDirectLight& light, const Vec3d& centre, float radius)
    {
        if (light.ConeScale <= 0.0f)
            return light.ConeOffset > 0.0f;
        const Vec3d toCentre = centre - light.Position;
        const float distance = toCentre.Magnitude();
        if (distance <= radius)
            return true;
        const float axisAngle = std::acos(std::clamp(toCentre.Dot(light.Direction) / distance, -1.0f, 1.0f));
        const float outerAngle = std::acos(std::clamp(SpotOuterCosine(light), -1.0f, 1.0f));
        return axisAngle < outerAngle + std::asin(radius / distance);
    }

    BakeDirectLight CarryLight(const BakeDirectLight& light, const Transform3f& mapping)
    {
        BakeDirectLight carried = light;
        carried.Position = mapping.TransformPoint(light.Position);
        carried.Direction = mapping.Rotation.RotateVector(light.Direction);
        return carried;
    }

    bool TakesTie(const LinkedBakeHalo& candidate, const LinkedBakeHalo& held)
    {
        if (candidate.Link.Value != held.Link.Value)
            return candidate.Link.Value < held.Link.Value;
        return candidate.Direction < held.Direction;
    }

    std::optional<ApertureCrossing> EnterFromFront(const ApertureFrame& aperture, const Vec3d& from, const Vec3d& to)
    {
        return CrossApertureFromFront(aperture, from, to, -ApertureTolerance::TransmissionInset);
    }
}

LinkedTransportCounters& LinkedTransportCounters::operator+=(const LinkedTransportCounters& other)
{
    PathCandidates += other.PathCandidates;
    PathsEvaluated += other.PathsEvaluated;
    PathsLit += other.PathsLit;
    ProbeRaysReaching += other.ProbeRaysReaching;
    ProbeRaysCrossing += other.ProbeRaysCrossing;
    ProbeRaysStopped += other.ProbeRaysStopped;
    return *this;
}

bool LightReachesAperture(const BakeDirectLight& light, const ApertureFrame& aperture)
{
    if (ApertureSignedDistance(aperture, light.Position) <= ApertureTolerance::PlaneSide)
        return false;
    const Vec2d coordinates = ApertureCoordinates(aperture, light.Position);
    const Vec3d nearest = aperture.Origin
        + aperture.Right * std::clamp(coordinates.X, -aperture.HalfExtents.X, aperture.HalfExtents.X)
        + aperture.Up * std::clamp(coordinates.Y, -aperture.HalfExtents.Y, aperture.HalfExtents.Y);
    if ((nearest - light.Position).SqrMagnitude() >= light.Range * light.Range)
        return false;
    if (light.Kind != BakeLightKind::Spot)
        return true;
    return SpotConeReachesSphere(light, aperture.Origin, aperture.HalfExtents.Magnitude());
}

LinkedBakeHalo BuildLinkedBakeHalo(LinkId link,
                                   std::uint32_t direction,
                                   const ApertureFrame& source,
                                   const ApertureFrame& destination,
                                   std::span<const BakeTriangle> sourceTriangles,
                                   std::span<const BakeDirectLight> sourceDirectLights,
                                   std::span<const BakeDirectLight> sourceBounceLights,
                                   float probeRayDistance)
{
    LinkedBakeHalo halo;
    halo.Link = link;
    halo.Direction = direction;
    halo.Source = source;
    halo.Destination = destination;
    halo.SourceToDestination = ApertureMapping(source, destination);
    halo.DestinationToSource = ApertureMapping(destination, source);
    halo.ProbeReach = GrownBy(ApertureBounds(source), std::max(probeRayDistance, 0.0f));

    for (const BakeDirectLight& light : sourceDirectLights)
        if (LightReachesAperture(light, source))
            halo.DirectLights.push_back(light);
    for (const BakeDirectLight& light : sourceBounceLights)
        if (SphereTouchesBox(light.Position, light.Range, halo.ProbeReach))
            halo.BounceLights.push_back(light);

    const Aabb3d lightmap = LightmapRegion(halo);
    const Aabb3d probes = ProbeRegion(halo);
    std::vector<BakeTriangle> lightmapTriangles;
    std::vector<BakeTriangle> probeTriangles;
    for (const BakeTriangle& triangle : sourceTriangles)
    {
        const bool forLightmap = !halo.DirectLights.empty() && TouchesRegion(triangle, lightmap);
        const bool forProbes = TouchesRegion(triangle, probes);
        if (forLightmap)
            lightmapTriangles.push_back(triangle);
        if (forProbes)
            probeTriangles.push_back(triangle);
        if (forLightmap || forProbes)
            halo.Triangles.push_back(triangle);
    }
    halo.LightmapTriangleHash = HashTriangles(lightmapTriangles);
    halo.ProbeTriangleHash = HashTriangles(probeTriangles);
    return halo;
}

void NarrowLinkedBakeHalo(LinkedBakeHalo& halo, bool lightmap, bool probes)
{
    if (!lightmap)
    {
        halo.DirectLights.clear();
        halo.LightmapTriangleHash = 0;
    }
    if (!probes)
    {
        halo.FeedsProbes = false;
        halo.BounceLights.clear();
        halo.FurtherApertures.clear();
        halo.ProbeTriangleHash = 0;
    }
    const bool keepsLightmap = !halo.DirectLights.empty();
    const Aabb3d lightmapRegion = LightmapRegion(halo);
    const Aabb3d probeRegion = ProbeRegion(halo);
    std::erase_if(halo.Triangles, [&](const BakeTriangle& triangle)
    {
        return !(keepsLightmap && TouchesRegion(triangle, lightmapRegion))
            && !(halo.FeedsProbes && TouchesRegion(triangle, probeRegion));
    });
}

void AddFurtherAperture(LinkedBakeHalo& halo, const ApertureFrame& further)
{
    if (halo.ProbeReach.Intersects(ApertureBounds(further)))
        halo.FurtherApertures.push_back(further);
}

bool LinkedLightReaches(const LinkedBakeHalo& halo, const Aabb3d& receivers)
{
    return !halo.DirectLights.empty()
        && GrownBy(receivers, LongestRange(halo.DirectLights)).Intersects(ApertureBounds(halo.Destination));
}

bool LinkedHaloReachesProbes(const LinkedBakeHalo& halo, const Aabb3d& probes, float probeRayDistance)
{
    // A ray crosses within its reach, or meets a surface there that light
    // through the aperture can still reach.
    const float reach = std::max(probeRayDistance, 0.0f) + LongestRange(halo.BounceLights);
    return GrownBy(probes, reach).Intersects(ApertureBounds(halo.Destination));
}

std::vector<LinkedBakeDomain> BuildLinkedBakeDomains(std::span<const LinkedBakeHalo* const> halos)
{
    std::vector<LinkedBakeDomain> domains(halos.size());
    for (std::size_t i = 0; i < halos.size(); ++i)
    {
        const LinkedBakeHalo& halo = *halos[i];
        LinkedBakeDomain& domain = domains[i];
        domain.Halo = &halo;
        domain.Occluders.Build(halo.Triangles);
        for (const BakeDirectLight& light : halo.DirectLights)
            domain.CarriedDirectLights.push_back(CarryLight(light, halo.SourceToDestination));
        for (const BakeDirectLight& light : halo.BounceLights)
            domain.CarriedBounceLights.push_back(CarryLight(light, halo.SourceToDestination));
    }
    return domains;
}

bool FirstHitBeyondAperture(const BakeBvh& sourceOccluders,
                            const Vec3d& point,
                            const Vec3d& direction,
                            float maxDistance,
                            BakeBvhHit& hit)
{
    const Vec3d origin = point - direction * ApertureTolerance::Cover;
    if (!sourceOccluders.FirstHit(origin, direction, maxDistance + ApertureTolerance::Cover, hit))
        return false;
    hit.T = std::max(0.0, hit.T - ApertureTolerance::Cover);
    return true;
}

bool TransmittedPathVisible(const BakeBvh& destinationOccluders,
                            const Vec3d& receiver,
                            const Vec3d& destinationCrossing,
                            const BakeBvh& sourceOccluders,
                            const Vec3d& sourceCrossing,
                            const Vec3d& light)
{
    // As BakeBvh::SegmentOccluded, the light itself is no blocker.
    constexpr float kLightEndFraction = 1.0f - 1.0e-4f;
    BakeBvhHit hit;
    const Vec3d toCrossing = destinationCrossing - receiver;
    const float crossingDistance = toCrossing.Magnitude();
    if (crossingDistance > 0.0f
        && destinationOccluders.FirstHit(receiver, toCrossing / crossingDistance,
                                         crossingDistance + ApertureTolerance::Cover, hit))
        return false;
    const Vec3d toLight = light - sourceCrossing;
    const float lightDistance = toLight.Magnitude();
    return lightDistance <= 0.0f
        || !FirstHitBeyondAperture(sourceOccluders, sourceCrossing, toLight / lightDistance,
                                   lightDistance * kLightEndFraction, hit);
}

Vec3d EvaluateTransmittedRadiance(const Vec3d& worldPosition,
                                  const Vec3d& worldNormal,
                                  std::span<const LinkedBakeDomain> domains,
                                  LinkedLightSet lights,
                                  const BakeBvh& destinationOccluders,
                                  const DirectLightBakeParams& params,
                                  LinkedTransportCounters& counters)
{
    const Vec3d receiver = worldPosition + worldNormal * params.NormalOffset;
    Vec3d accum(0.0f, 0.0f, 0.0f);
    for (const LinkedBakeDomain& domain : domains)
    {
        const LinkedBakeHalo& halo = *domain.Halo;
        const bool direct = lights == LinkedLightSet::Direct;
        const std::span<const BakeDirectLight> sourceLights = direct ? halo.DirectLights : halo.BounceLights;
        const std::span<const BakeDirectLight> carriedLights =
            direct ? domain.CarriedDirectLights : domain.CarriedBounceLights;
        for (std::size_t i = 0; i < carriedLights.size(); ++i)
        {
            ++counters.PathCandidates;
            const BakeDirectLight& carried = carriedLights[i];
            const std::optional<ApertureCrossing> crossing =
                EnterFromFront(halo.Destination, worldPosition, carried.Position);
            if (!crossing)
                continue;
            const Vec3d contribution = EvaluateUnoccludedDirect(worldPosition, worldNormal, carried, params);
            if (IsZeroRadiance(contribution))
                continue;
            ++counters.PathsEvaluated;
            if (!TransmittedPathVisible(destinationOccluders, receiver, crossing->Point, domain.Occluders,
                                        halo.DestinationToSource.TransformPoint(crossing->Point),
                                        sourceLights[i].Position))
                continue;
            ++counters.PathsLit;
            accum += contribution;
        }
    }
    return accum;
}

std::optional<LinkedRayCrossing> FindLinkedRayCrossing(std::span<const LinkedBakeDomain> domains,
                                                       const Vec3d& origin,
                                                       const Vec3d& direction,
                                                       float maxDistance)
{
    const Vec3d end = origin + direction * maxDistance;
    std::optional<LinkedRayCrossing> nearest;
    Vec3d nearestPoint = Vec3d::Zero();
    for (const LinkedBakeDomain& domain : domains)
    {
        if (!domain.Halo->FeedsProbes)
            continue;
        const std::optional<ApertureCrossing> crossing = EnterFromFront(domain.Halo->Destination, origin, end);
        if (!crossing)
            continue;
        const float distance = crossing->Fraction * maxDistance;
        if (nearest && (distance > nearest->Distance
                        || (distance == nearest->Distance && !TakesTie(*domain.Halo, *nearest->Domain->Halo))))
            continue;
        nearest = LinkedRayCrossing{ .Domain = &domain, .Distance = distance };
        nearestPoint = crossing->Point;
    }
    if (!nearest)
        return std::nullopt;
    const LinkedBakeHalo& halo = *nearest->Domain->Halo;
    nearest->Origin = halo.DestinationToSource.TransformPoint(nearestPoint);
    nearest->Direction = halo.DestinationToSource.Rotation.RotateVector(direction);
    return nearest;
}

bool RayMeetsFurtherAperture(const LinkedBakeHalo& halo,
                             const Vec3d& origin,
                             const Vec3d& direction,
                             float distance)
{
    const Vec3d end = origin + direction * distance;
    return std::ranges::any_of(halo.FurtherApertures, [&](const ApertureFrame& aperture)
                               { return EnterFromFront(aperture, origin, end).has_value(); });
}
