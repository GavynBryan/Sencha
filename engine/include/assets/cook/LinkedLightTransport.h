#pragma once

#include <assets/cook/BakeBvh.h>
#include <assets/cook/DirectLightBake.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Baked light carried through static links. The optical model and the rules
// are in docs/renderer/baked-lighting.md, "Light through links".

// What the world cook gives the zone holding one link's destination aperture
// for one direction of travel: light leaves the source aperture's front and
// arrives at the destination aperture's front. Triangles, lights and the
// further apertures are in source coordinates. The source triangles are their
// own domain, never part of the destination's occluders.
struct LinkedBakeHalo
{
    LinkId Link{};
    // The DockDirection bit this halo carries: AToB when the destination is
    // the link's endpoint B, BToA when it is A.
    std::uint32_t Direction = 0;
    ApertureFrame Destination{};
    ApertureFrame Source{};
    Transform3f SourceToDestination{};
    Transform3f DestinationToSource{};
    std::vector<BakeTriangle> Triangles;
    std::uint64_t TriangleHash = 0;
    // Direct lights whose range and cone reach the source rectangle.
    std::vector<BakeDirectLight> DirectLights;
    // Direct and Indirect lights that reach the region a probe ray continued
    // through the source aperture can hit.
    std::vector<BakeDirectLight> BounceLights;
    // Apertures in the source zone that receive light through another link. A
    // probe ray that has already crossed stops at them (one hop).
    std::vector<ApertureFrame> FurtherApertures;
};

// Whether a light in front of the aperture reaches its rectangle within its
// range and, for a spot, its cone. Conservative for the cone.
[[nodiscard]] bool LightReachesAperture(const BakeDirectLight& light, const ApertureFrame& aperture);

// Builds one halo, culling the source side to what can matter: lights that
// reach the source rectangle, bounce lights that reach `probeRayDistance` of it,
// and triangles in the box those lights and that reach span. FurtherApertures
// is left for the caller, which knows every link.
[[nodiscard]] LinkedBakeHalo BuildLinkedBakeHalo(LinkId link,
                                                 std::uint32_t direction,
                                                 const ApertureFrame& source,
                                                 const ApertureFrame& destination,
                                                 std::span<const BakeTriangle> sourceTriangles,
                                                 std::span<const BakeDirectLight> sourceDirectLights,
                                                 std::span<const BakeDirectLight> sourceBounceLights,
                                                 float probeRayDistance);

// One halo prepared for a bake: its occluders built, its lights carried into
// destination coordinates (index for index with the halo's lists). The halo
// must outlive the domain.
struct LinkedBakeDomain
{
    const LinkedBakeHalo* Halo = nullptr;
    BakeBvh Occluders;
    std::vector<BakeDirectLight> CarriedDirectLights;
    std::vector<BakeDirectLight> CarriedBounceLights;
};

[[nodiscard]] std::vector<LinkedBakeDomain> BuildLinkedBakeDomains(
    std::span<const LinkedBakeHalo* const> halos);

struct LinkedTransportCounters
{
    // Sample and carried-light pairs tested against the destination rectangle.
    std::uint64_t PathCandidates = 0;
    // Pairs whose path passed the rectangle and the light's range and cone;
    // each traces up to two visibility segments.
    std::uint64_t PathsEvaluated = 0;
    std::uint64_t PathsLit = 0;
    // Probe rays whose line met a destination aperture from the front,
    // whether or not geometry came first.
    std::uint64_t ProbeRaysReaching = 0;
    // Probe rays that met the aperture before any geometry and continued.
    std::uint64_t ProbeRaysCrossing = 0;
    // Continued probe rays that met a further aperture and ended there.
    std::uint64_t ProbeRaysStopped = 0;

    LinkedTransportCounters& operator+=(const LinkedTransportCounters& other);
    friend bool operator==(const LinkedTransportCounters&, const LinkedTransportCounters&) = default;
};

enum class LinkedLightSet : std::uint8_t
{
    Direct,
    Bounce,
};

// Both segments of a transmitted path are clear: receiver to the destination
// crossing in the destination's occluders, and the source crossing to the
// light in the source domain's. Geometry within ApertureTolerance::Cover of
// either crossing blocks.
[[nodiscard]] bool TransmittedPathVisible(const BakeBvh& destinationOccluders,
                                          const Vec3d& receiver,
                                          const Vec3d& destinationCrossing,
                                          const BakeBvh& sourceOccluders,
                                          const Vec3d& sourceCrossing,
                                          const Vec3d& light);

// The radiance arriving at a destination surface point through every domain:
// each carried light whose path from the point passes strictly inside the
// destination rectangle, with both segments clear.
[[nodiscard]] Vec3d EvaluateTransmittedRadiance(const Vec3d& worldPosition,
                                                const Vec3d& worldNormal,
                                                std::span<const LinkedBakeDomain> domains,
                                                LinkedLightSet lights,
                                                const BakeBvh& destinationOccluders,
                                                const DirectLightBakeParams& params,
                                                LinkedTransportCounters& counters);

// A ray's passage through the nearest destination aperture it meets from the
// front within `maxDistance`, strictly inside the rectangle, carried into the
// source domain. The lower link id, then direction bit, wins a tie.
struct LinkedRayCrossing
{
    const LinkedBakeDomain* Domain = nullptr;
    float Distance = 0.0f;
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Zero();
};

[[nodiscard]] std::optional<LinkedRayCrossing> FindLinkedRayCrossing(
    std::span<const LinkedBakeDomain> domains,
    const Vec3d& origin,
    const Vec3d& direction,
    float maxDistance);

// The nearest source-domain hit along a unit direction from a point on the
// source aperture, with T measured from that point. Geometry within
// ApertureTolerance::Cover behind the plane counts, at T zero.
[[nodiscard]] bool FirstHitBeyondAperture(const BakeBvh& sourceOccluders,
                                          const Vec3d& point,
                                          const Vec3d& direction,
                                          float maxDistance,
                                          BakeBvhHit& hit);

// Whether a ray continued into a source domain meets one of its further
// apertures from the front within `distance`.
[[nodiscard]] bool RayMeetsFurtherAperture(const LinkedBakeHalo& halo,
                                           const Vec3d& origin,
                                           const Vec3d& direction,
                                           float distance);
