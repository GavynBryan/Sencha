#pragma once

#include "BoxTriangles.h"

#include <math/Angle.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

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

    void AddSolid(const Vec3d& min, const Vec3d& max) { AppendBox(Triangles, min, max, true); }

    void TurnAboutUp(float degrees)
    {
        const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees));
        for (Triangle3d& triangle : Triangles)
            triangle = { turn.RotateVector(triangle.V0), turn.RotateVector(triangle.V1),
                         turn.RotateVector(triangle.V2) };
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
}
