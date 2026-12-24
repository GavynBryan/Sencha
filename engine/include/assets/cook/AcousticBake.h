#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/TriangleBvh.h>
#include <spatial/acoustic/AcousticZone.h>

#include <cstdint>
#include <span>

class JobSystem;

struct AcousticBakeParams
{
    // Metres across the smallest cell, used where surfaces are.
    float SmallestCell = 0.4f;
    // A zone that needs more doubles its smallest cell until it does not.
    std::uint32_t MaxCells = 1u << 20u;
    // A zone that needs more fails.
    std::uint32_t MaxNodes = kMaxAcousticNodes;
};

struct AcousticBakeInput
{
    // The zone's own triangles first, then those of its neighbours that reach it,
    // as AssembleProbeBakeTriangles orders them. Bodies that open and close stay out.
    const TriangleBvh& Geometry;
    std::uint32_t OwnTriangleCount = 0;
    // One for each of the zone's own triangles, or empty when all are material 0.
    std::span<const std::uint8_t> Materials;
    // Nothing is baked for one with no inside.
    Aabb3d Zone;
    // Where something that opens stands. When it shuts what it stands in, the air on its two sides is two nodes,
    // with an opening there.
    std::span<const ApertureFrame> Partings = {};
};

enum class AcousticBakeStatus : std::uint8_t
{
    Baked,
    TooManyNodes,
};

struct AcousticBakeResult
{
    AcousticBakeStatus Status = AcousticBakeStatus::Baked;
    // The nodes the zone needs, over the limit or not.
    std::uint32_t NodeCount = 0;
    std::uint32_t CellCount = 0;
    // Metres across the smallest cell used: more than asked for when the cells reached their limit.
    float SmallestCell = 0.0f;
    // Gaps between two nodes too narrow to measure, which join nothing.
    std::uint32_t GapsLeftOut = 0;
    // Partings given up because a limit was reached with them and not without.
    std::uint32_t PartingsLeftOut = 0;
    // Empty unless Baked.
    AcousticZone Zone;
};

// Finds the air of one zone, the regions of it that can broadly see one another, and where they
// meet. The same input gives the same bytes, with workers or without.
[[nodiscard]] AcousticBakeResult BakeAcousticZone(const AcousticBakeInput& input, const AcousticBakeParams& params,
                                                  JobSystem* jobs = nullptr);
