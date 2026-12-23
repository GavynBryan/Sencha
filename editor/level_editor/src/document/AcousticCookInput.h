#pragma once

#include <assets/cook/AcousticBake.h>
#include <assets/cook/ProbeBake.h>
#include <assets/cook/StaticCollisionGeometry.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Triangle3d.h>

#include <optional>
#include <span>
#include <vector>

// What a zone's acoustics are baked from, besides its own solids.
struct AcousticCookInput
{
    AcousticBakeParams Params;
    Aabb3d Zone; // the space baked: around the zone's solids, and the air over them
    // The neighbours' triangles that reach into Zone, in an order that says nothing of whose they are.
    std::vector<Triangle3d> NeighbourSolids;
};

// Nothing for a zone with nothing solid in it.
[[nodiscard]] std::optional<AcousticCookInput> CollectAcousticCookInput(const StaticCollisionGeometry& solid,
                                                                        std::span<const ProbeHaloZone> neighbours);

[[nodiscard]] AcousticBakeResult BakeAcoustics(const StaticCollisionGeometry& solid, const AcousticCookInput& input);
