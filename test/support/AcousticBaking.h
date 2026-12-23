#pragma once

#include "WalledRooms.h"

#include <assets/cook/AcousticBake.h>

#include <cstdint>
#include <span>

// Bakes a level by itself, every triangle its own.
namespace WalledRooms
{
inline AcousticBakeResult Bake(const Level& level, const Aabb3d& zone, const AcousticBakeParams& params = {},
                               JobSystem* jobs = nullptr, std::span<const ApertureFrame> partings = {})
{
    TriangleBvh geometry;
    geometry.Build(level.Triangles);
    return BakeAcousticZone({ .Geometry = geometry,
                              .OwnTriangleCount = static_cast<std::uint32_t>(level.Triangles.size()),
                              .Materials = {},
                              .Zone = zone,
                              .Partings = partings },
                            params, jobs);
}

inline AcousticBakeResult Bake(const Level& level, const AcousticBakeParams& params = {}, JobSystem* jobs = nullptr)
{
    return Bake(level, level.Bounds(), params, jobs);
}

inline AcousticBakeResult BakeParted(const Level& level, std::span<const ApertureFrame> partings)
{
    return Bake(level, level.Bounds(), {}, nullptr, partings);
}

// A shut door that stands across x.
inline ApertureFrame DoorAcrossX(const Vec3d& middle, const Vec2d& halfExtents)
{
    ApertureFrame door;
    door.Origin = middle;
    door.Normal = Vec3d(1.0f, 0.0f, 0.0f);
    door.Right = door.Up.Cross(door.Normal);
    door.HalfExtents = halfExtents;
    return door;
}
}
