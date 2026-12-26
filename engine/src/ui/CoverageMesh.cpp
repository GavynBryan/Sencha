#include "CoverageMesh.h"

#include <algorithm>
#include <cstddef>

namespace
{
// How far a corner's fringe may reach beyond its edges, as a multiple of the
// fringe: a sharp corner's mitre otherwise runs out to a spike.
constexpr float kMitreLimit = 2.0f;
} // namespace

std::uint32_t AppendOutline(std::span<const Vec2d> outline, float feather, OutlineSide side, CoverageMesh& mesh)
{
    const std::size_t count = outline.size();
    float area = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        const Vec2d& a = outline[i];
        const Vec2d& b = outline[(i + 1) % count];
        area += a.X * b.Y - b.X * a.Y;
    }
    const bool outwardIsLeft = (area > 0.0f) == (side == OutlineSide::Hole);
    std::vector<Vec2d> normals(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        Vec2d edge = outline[(i + 1) % count] - outline[i];
        if (edge.Magnitude() > 1e-6f)
            edge = edge.Normalized();
        normals[i] = outwardIsLeft ? Vec2d(-edge.Y, edge.X) : Vec2d(edge.Y, -edge.X);
    }

    const float half = feather * 0.5f;
    const std::uint32_t inner = static_cast<std::uint32_t>(mesh.Positions.size());
    const std::uint32_t outer = inner + static_cast<std::uint32_t>(count);
    std::vector<Vec2d> mitres(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        Vec2d mitre = (normals[(i + count - 1) % count] + normals[i]) * 0.5f;
        const float length2 = mitre.SqrMagnitude();
        if (length2 > 1e-6f)
            mitre = mitre * std::min(1.0f / length2, kMitreLimit * kMitreLimit);
        mitres[i] = mitre * half;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        mesh.Positions.push_back(outline[i] - mitres[i]);
        mesh.Coverage.push_back(1.0f);
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        mesh.Positions.push_back(outline[i] + mitres[i]);
        mesh.Coverage.push_back(0.0f);
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const std::uint32_t next = (i + 1) % static_cast<std::uint32_t>(count);
        mesh.Indices.insert(mesh.Indices.end(),
                            { inner + i, inner + next, outer + next, inner + i, outer + next, outer + i });
    }
    return inner;
}
