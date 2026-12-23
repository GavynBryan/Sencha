#pragma once

#include "BoxTriangles.h"

#include <math/Angle.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/AabbDistance.h>

#include <algorithm>
#include <limits>
#include <span>
#include <vector>

// Rooms made of closed boxes, joined by holes in the walls between them.
namespace WalledRooms
{
inline constexpr float kWall = 0.2f;

// Closed boxes, as brushes are, and the space they stand in.
struct Level
{
    std::vector<Triangle3d> Triangles;
    std::vector<Aabb3d> Solids;  // before any turn
    float TurnedDegrees = 0.0f;

    void AddSolid(const Vec3d& min, const Vec3d& max)
    {
        AppendBox(Triangles, min, max, true);
        Solids.emplace_back(min, max);
    }

    void Move(const Vec3d& by)
    {
        for (Triangle3d& triangle : Triangles)
            triangle = { triangle.V0 + by, triangle.V1 + by, triangle.V2 + by };
        for (Aabb3d& solid : Solids)
            solid = { solid.Min + by, solid.Max + by };
    }

    // Once, and after everything is added.
    void TurnAboutUp(float degrees)
    {
        TurnedDegrees = degrees;
        const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees));
        for (Triangle3d& triangle : Triangles)
            triangle = { turn.RotateVector(triangle.V0), turn.RotateVector(triangle.V1),
                         turn.RotateVector(triangle.V2) };
    }

    // Metres into the nearest solid, or below zero the metres of air to it.
    [[nodiscard]] float DepthInSolid(const Vec3d& position) const
    {
        const Vec3d place = Quatf::FromAxisAngle(Vec3d::Up(), -ToRadians(TurnedDegrees)).RotateVector(position);
        float deepest = -std::numeric_limits<float>::max();
        for (const Aabb3d& solid : Solids)
        {
            const float outside = DistanceToBounds(place, solid);
            const Vec3d in = Vec3d(std::min(place.X - solid.Min.X, solid.Max.X - place.X),
                                   std::min(place.Y - solid.Min.Y, solid.Max.Y - place.Y),
                                   std::min(place.Z - solid.Min.Z, solid.Max.Z - place.Z));
            deepest = std::max(deepest, outside > 0.0f ? -outside : std::min({ in.X, in.Y, in.Z }));
        }
        return deepest;
    }

    [[nodiscard]] Aabb3d Bounds() const
    {
        Aabb3d bounds = Aabb3d::Empty();
        for (const Triangle3d& triangle : Triangles)
            bounds.ExpandToInclude(BoundsOf(triangle));
        return bounds;
    }
};

// A hole through a wall that stands across x, by where it is along z and y.
struct Hole
{
    float ZMin, ZMax, YMin, YMax;
};

inline constexpr Hole kDoor{ 2.5f, 3.5f, 0.0f, 2.1f };
inline constexpr Hole kWindow{ 4.5f, 5.3f, 1.0f, 1.8f };
inline constexpr float kRoom = 6.0f;
inline constexpr float kHeight = 3.0f;

// The wall from x to x + thickness, its holes in order along z and none over another.
inline void AddWallWithHoles(Level& level, float x, float thickness, std::span<const Hole> holes)
{
    float z = 0.0f;
    for (const Hole& hole : holes)
    {
        level.AddSolid({ x, 0.0f, z }, { x + thickness, kHeight, hole.ZMin });
        if (hole.YMin > 0.0f)
            level.AddSolid({ x, 0.0f, hole.ZMin }, { x + thickness, hole.YMin, hole.ZMax });
        level.AddSolid({ x, hole.YMax, hole.ZMin }, { x + thickness, kHeight, hole.ZMax });
        z = hole.ZMax;
    }
    level.AddSolid({ x, 0.0f, z }, { x + thickness, kHeight, kRoom });
}

// Floor, ceiling and four outer walls around the air from the origin to `size`.
inline void AddShell(Level& level, const Vec3d& size)
{
    const float x = size.X, y = size.Y, z = size.Z;
    level.AddSolid({ -kWall, -kWall, -kWall }, { x + kWall, 0.0f, z + kWall });
    level.AddSolid({ -kWall, y, -kWall }, { x + kWall, y + kWall, z + kWall });
    level.AddSolid({ -kWall, 0.0f, -kWall }, { 0.0f, y, z + kWall });
    level.AddSolid({ x, 0.0f, -kWall }, { x + kWall, y, z + kWall });
    level.AddSolid({ 0.0f, 0.0f, -kWall }, { x, y, 0.0f });
    level.AddSolid({ 0.0f, 0.0f, z }, { x, y, z + kWall });
}

// Two rooms six metres square, the wall between them starting at x = 6.
inline Level TwoRooms(std::span<const Hole> holes, float thickness = kWall)
{
    Level level;
    AddShell(level, { kRoom * 2.0f + thickness, kHeight, kRoom });
    AddWallWithHoles(level, kRoom, thickness, holes);
    return level;
}

// Rooms along each side of FurnishedRooms, and metres from one to the next.
inline constexpr int kSide = 3;
inline constexpr float kPitch = kRoom + kWall;

// Three rooms by three, a doorway between each two that share a wall, and every room full of
// things to hide behind.
inline Level FurnishedRooms()
{
    constexpr float kAll = kPitch * kSide - kWall;
    Level level;
    AddShell(level, { kAll, kHeight, kAll });
    for (int across = 1; across < kSide; ++across)
    {
        const float wall = static_cast<float>(across) * kPitch - kWall;
        for (int along = 0; along < kSide; ++along)
        {
            const float at = static_cast<float>(along) * kPitch;
            const float door = at + 1.5f + static_cast<float>(along);
            const float end = along + 1 < kSide ? at + kPitch : kAll;
            level.AddSolid({ wall, 0.0f, at }, { wall + kWall, kHeight, door });
            level.AddSolid({ wall, 2.1f, door }, { wall + kWall, kHeight, door + 1.0f });
            level.AddSolid({ wall, 0.0f, door + 1.0f }, { wall + kWall, kHeight, end });
            level.AddSolid({ at, 0.0f, wall }, { door, kHeight, wall + kWall });
            level.AddSolid({ door, 2.1f, wall }, { door + 1.0f, kHeight, wall + kWall });
            level.AddSolid({ door + 1.0f, 0.0f, wall }, { end, kHeight, wall + kWall });
        }
    }
    for (int x = 0; x < kSide; ++x)
        for (int z = 0; z < kSide; ++z)
        {
            const Vec3d corner(static_cast<float>(x) * kPitch, 0.0f, static_cast<float>(z) * kPitch);
            const auto add = [&](const Vec3d& min, const Vec3d& max) { level.AddSolid(corner + min, corner + max); };
            add({ 3.6f, 0.72f, 3.9f }, { 5.2f, 0.77f, 4.8f });  // a table and its legs
            for (const float legX : { 3.65f, 5.1f })
                for (const float legZ : { 3.95f, 4.7f })
                    add({ legX, 0.0f, legZ }, { legX + 0.05f, 0.72f, legZ + 0.05f });
            for (int shelf = 0; shelf < 6; ++shelf)             // shelves with a back and sides
                add({ 0.3f, 0.35f * static_cast<float>(shelf), 5.6f },
                    { 1.2f, 0.35f * static_cast<float>(shelf) + 0.03f, 5.95f });
            add({ 0.27f, 0.0f, 5.6f }, { 0.3f, 1.8f, 6.0f });
            add({ 1.2f, 0.0f, 5.6f }, { 1.23f, 1.8f, 6.0f });
            add({ 0.3f, 0.0f, 5.95f }, { 1.2f, 1.8f, 6.0f });
            add({ 1.0f, 0.0f, 3.0f }, { 2.0f, 1.0f, 4.0f });    // crates a gap apart
            add({ 2.1f, 0.0f, 3.1f }, { 3.0f, 0.9f, 4.0f });
            add({ 1.3f, 1.0f, 3.2f }, { 2.1f, 1.8f, 3.9f });
        }
    return level;
}
}
