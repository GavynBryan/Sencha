#pragma once

#include "WalledRooms.h"

#include <assets/cook/AcousticBake.h>

#include <cstdint>

// Bakes a level by itself, every triangle its own.
namespace WalledRooms
{
inline AcousticBakeResult Bake(const Level& level, const Aabb3d& zone, const AcousticBakeParams& params = {},
                        JobSystem* jobs = nullptr)
{
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    return BakeAcousticZone({ .Geometry = geometry,
                              .OwnTriangleCount = static_cast<std::uint32_t>(level.Triangles.size()),
                              .Materials = {},
                              .Zone = zone },
                            params, jobs);
}

inline AcousticBakeResult Bake(const Level& level, const AcousticBakeParams& params = {}, JobSystem* jobs = nullptr)
{
    return Bake(level, level.Bounds(), params, jobs);
}
}
