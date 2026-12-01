#pragma once

#include <assets/cook/BakeBvh.h>
#include <assets/cook/DirectLightBake.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Baked light carried through static links. The optical model and the rules
// are in docs/renderer/baked-lighting.md, "Light through links".

// One direction of one link, for the zone holding its destination aperture.
// Source-side data is in source coordinates and is a domain of its own.
struct LinkedBakeHalo
{
    LinkId Link{};
    // DockDirectionAToB when the destination is endpoint B, BToA when it is A.
    std::uint32_t Direction = 0;
    ApertureFrame Destination{};
    ApertureFrame Source{};
    Transform3f SourceToDestination{};
    Transform3f DestinationToSource{};
    // The source box a continued probe ray stays in.
    Aabb3d ProbeReach = Aabb3d::Empty();
    // Followed by the destination's probe rays; DirectLights feed its lightmap.
    bool FeedsProbes = true;
    std::vector<BakeTriangle> Triangles;
    // Of the triangles each use can meet, so each restales only its own product.
    std::uint64_t LightmapTriangleHash = 0;
    std::uint64_t ProbeTriangleHash = 0;
    std::vector<BakeDirectLight> DirectLights;
    std::vector<BakeDirectLight> BounceLights;
    // Where a probe ray that has already crossed ends (one hop).
    std::vector<ApertureFrame> FurtherApertures;
};

// Whether a light in front of the aperture reaches its rectangle within its
// range and, for a spot, its cone. Conservative for the cone.
[[nodiscard]] bool LightReachesAperture(const BakeDirectLight& light, const ApertureFrame& aperture);

// Keeps the Direct lights that reach the source rectangle, the bounce lights
// within `probeRayDistance` of it, and the triangles either use can meet. The
// caller, which knows every link, adds further apertures (AddFurtherAperture).
[[nodiscard]] LinkedBakeHalo BuildLinkedBakeHalo(LinkId link,
                                                 std::uint32_t direction,
                                                 const ApertureFrame& source,
                                                 const ApertureFrame& destination,
                                                 std::span<const BakeTriangle> sourceTriangles,
                                                 std::span<const BakeDirectLight> sourceDirectLights,
                                                 std::span<const BakeDirectLight> sourceBounceLights,
                                                 float probeRayDistance);

// Drops a use the destination will not bake, with the lights and triangles
// only it needed. The kept use's triangle hash does not change.
void NarrowLinkedBakeHalo(LinkedBakeHalo& halo, bool lightmap, bool probes);

// Records a further aperture when a continued probe ray could reach it.
void AddFurtherAperture(LinkedBakeHalo& halo, const ApertureFrame& further);

// Whether carried Direct light can reach receivers within `receivers`, and
// whether probes within `probes` can see through or be bounced into by the
// destination aperture; both boxes in destination coordinates.
[[nodiscard]] bool LinkedLightReaches(const LinkedBakeHalo& halo, const Aabb3d& receivers);
[[nodiscard]] bool LinkedHaloReachesProbes(const LinkedBakeHalo& halo, const Aabb3d& probes,
                                           float probeRayDistance);

// A halo prepared for a bake, its lights carried into destination coordinates
// index for index. The halo must outlive the domain.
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
    // Sample and carried-light pairs tested against the rectangle.
    std::uint64_t PathCandidates = 0;
    // Pairs that passed it and the light's range and cone, then traced.
    std::uint64_t PathsEvaluated = 0;
    std::uint64_t PathsLit = 0;
    // Rays that met an aperture from the front, whether or not geometry came first.
    std::uint64_t ProbeRaysReaching = 0;
    std::uint64_t ProbeRaysCrossing = 0;
    // Crossed rays that ended at a further aperture.
    std::uint64_t ProbeRaysStopped = 0;

    LinkedTransportCounters& operator+=(const LinkedTransportCounters& other);
    friend bool operator==(const LinkedTransportCounters&, const LinkedTransportCounters&) = default;
};

enum class LinkedLightSet : std::uint8_t
{
    Direct,
    Bounce,
};

// Receiver to destination crossing is clear of the destination's occluders,
// and source crossing to light of the source domain's. Geometry within
// ApertureTolerance::Cover of either crossing blocks.
[[nodiscard]] bool TransmittedPathVisible(const BakeBvh& destinationOccluders,
                                          const Vec3d& receiver,
                                          const Vec3d& destinationCrossing,
                                          const BakeBvh& sourceOccluders,
                                          const Vec3d& sourceCrossing,
                                          const Vec3d& light);

// The radiance reaching a destination surface point through every domain, from
// each carried light whose path passes strictly inside the rectangle.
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
// source aperture. Geometry up to ApertureTolerance::Cover behind it counts.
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
