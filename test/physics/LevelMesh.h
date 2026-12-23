#pragma once

// Floors and steps as a level's mesh has them, for a capsule to walk over.

#include <math/Vec.h>

#include <vector>

inline constexpr float kMeshHalfWidth = 40.0f;

class LevelMesh
{
public:
    void Quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d)
    {
        Triangles.insert(Triangles.end(), { a, b, c, a, c, d });
    }

    void Floor(float fromX, float toX, float height)
    {
        AcrossTheMesh(Vec3d(fromX, height, 0.0f), Vec3d(toX, height, 0.0f));
    }

    // Faces -X.
    void Riser(float x, float bottom, float top) { AcrossTheMesh(Vec3d(x, bottom, 0.0f), Vec3d(x, top, 0.0f)); }

    // Faces -X and up.
    void Slope(float fromX, float fromY, float toX, float toY)
    {
        AcrossTheMesh(Vec3d(fromX, fromY, 0.0f), Vec3d(toX, toY, 0.0f));
    }

    // Faces -Z.
    void Wall(float z)
    {
        constexpr float w = kMeshHalfWidth;
        Quad(Vec3d(-w, -1.0f, z), Vec3d(-w, 4.0f, z), Vec3d(w, 4.0f, z), Vec3d(w, -1.0f, z));
    }

    // A strip from one line along Z to another, the width of the mesh.
    void AcrossTheMesh(const Vec3d& from, const Vec3d& to)
    {
        const Vec3d side(0.0f, 0.0f, kMeshHalfWidth);
        Quad(from - side, from + side, to + side, to - side);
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
    mesh.Floor(-kMeshHalfWidth, 1.0f, 0.0f);
    for (int step = 0; step < count; ++step)
    {
        const float x = 1.0f + tread * static_cast<float>(step);
        const float bottom = rise * static_cast<float>(step);
        const float top = bottom + rise;
        mesh.Riser(x, bottom, top - nosing.Drop);
        if (nosing.Run > 0.0f)
            mesh.Slope(x, top - nosing.Drop, x + nosing.Run, top);
        mesh.Floor(x + nosing.Run, step + 1 < count ? x + tread : kMeshHalfWidth, top);
    }
    return mesh;
}
