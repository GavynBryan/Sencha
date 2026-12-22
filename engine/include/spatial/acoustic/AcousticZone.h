#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/TriangleBvh.h>
#include <spatial/acoustic/AcousticCells.h>

#include <cstdint>
#include <vector>

// A region of air whose parts can broadly see one another.
struct AcousticNode
{
    Vec3d Centre;   // in the air, near the middle of it
    Aabb3d Bounds;
};

// Where two nodes meet. Frame.Normal points from NodeA into NodeB, and the
// frame's rectangle holds every part that is open.
struct AcousticOpening
{
    std::uint32_t NodeA = kNoAcousticNode;
    std::uint32_t NodeB = kNoAcousticNode;
    ApertureFrame Frame;
    float Area = 0.0f;   // square metres that are open, at most the rectangle's
    float Depth = 0.0f;  // metres of wall it passes through; 0 where no wall has both faces near
};

// How sound can move through one zone, baked from its geometry and only read.
struct AcousticZone
{
    AcousticCells Cells;
    std::vector<AcousticNode> Nodes;
    std::vector<AcousticOpening> Openings;

    // The zone's own surfaces, then its neighbours' that reach into it. Only its
    // own count toward what a line crosses, so two zones never count one wall twice.
    TriangleBvh Surfaces;
    std::uint32_t OwnSurfaceCount = 0;
    // For each of its own, its place in the list of surface names kept beside the zone.
    std::vector<std::uint8_t> SurfaceMaterials;
};

// The node whose air `position` is in, or kNoAcousticNode inside something solid or outside the zone.
[[nodiscard]] std::uint32_t FindAcousticNode(const AcousticZone& zone, const Vec3d& position);
