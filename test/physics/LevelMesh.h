#pragma once

// Floors and steps as a level's mesh has them, for a capsule to walk over.

#include <math/Vec.h>

#include <vector>

inline constexpr float kReach = 40.0f;

class LevelMesh
{
public:
    void Quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d)
    {
        Triangles.insert(Triangles.end(), { a, b, c, a, c, d });
    }

    void Level(float from, float to, float height)
    {
        Quad(Vec3d(from, height, -kReach), Vec3d(from, height, kReach), Vec3d(to, height, kReach),
             Vec3d(to, height, -kReach));
    }

    // Faces -X.
    void Riser(float x, float bottom, float top)
    {
        Quad(Vec3d(x, bottom, -kReach), Vec3d(x, bottom, kReach), Vec3d(x, top, kReach), Vec3d(x, top, -kReach));
    }

    // Faces -X and up.
    void Slope(float fromX, float fromY, float toX, float toY)
    {
        Quad(Vec3d(fromX, fromY, -kReach), Vec3d(fromX, fromY, kReach), Vec3d(toX, toY, kReach),
             Vec3d(toX, toY, -kReach));
    }

    // Faces -Z.
    void Wall(float z)
    {
        Quad(Vec3d(-kReach, -1.0f, z), Vec3d(-kReach, 4.0f, z), Vec3d(kReach, 4.0f, z), Vec3d(kReach, -1.0f, z));
    }

    std::vector<Vec3d> Triangles;
};

struct Nosing
{
    float Run = 0.0f;
    float Drop = 0.0f;
};

// A floor to x = 1 and `count` steps up from there, each with a bevel of `nosing` between its riser and tread.
inline LevelMesh Steps(int count, float rise, Nosing nosing = {})
{
    constexpr float tread = 0.4f;
    LevelMesh mesh;
    mesh.Level(-kReach, 1.0f, 0.0f);
    for (int step = 0; step < count; ++step)
    {
        const float x = 1.0f + tread * static_cast<float>(step);
        const float bottom = rise * static_cast<float>(step);
        const float top = bottom + rise;
        mesh.Riser(x, bottom, top - nosing.Drop);
        if (nosing.Run > 0.0f)
            mesh.Slope(x, top - nosing.Drop, x + nosing.Run, top);
        mesh.Level(x + nosing.Run, step + 1 < count ? x + tread : kReach, top);
    }
    return mesh;
}
