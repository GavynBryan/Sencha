#include "geometry/EvenSurfacePoints.h"

#include <assets/static_mesh/MeshGeometry.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
struct Corners
{
    std::array<std::uint32_t, 3> Vertices;
    std::array<Vec3d, 3> Positions;

    Corners(const MeshGeometry& mesh, std::size_t first)
    {
        for (std::size_t corner = 0; corner < 3; ++corner)
        {
            Vertices[corner] = mesh.Indices[first + corner];
            Positions[corner] = mesh.Vertices[Vertices[corner]].Position;
        }
    }

    [[nodiscard]] double Area() const
    {
        return 0.5 * (Positions[1] - Positions[0]).Cross(Positions[2] - Positions[0]).Magnitude();
    }

    // `u` and `v` are each from nought to one, and even over the square they make.
    [[nodiscard]] SurfacePoint At(double u, double v) const
    {
        if (u + v > 1.0)
        {
            u = 1.0 - u;
            v = 1.0 - v;
        }
        const std::array<double, 3> weights{ 1.0 - u - v, u, v };
        SurfacePoint point{ .Position = Vec3d::Zero(),
                            .Vertex = Vertices[static_cast<std::size_t>(std::ranges::max_element(weights) - weights.begin())] };
        for (std::size_t corner = 0; corner < 3; ++corner)
            point.Position += Positions[corner] * static_cast<float>(weights[corner]);
        return point;
    }
};
} // namespace

std::vector<SurfacePoint> EvenSurfacePoints(const MeshGeometry& mesh, std::size_t count)
{
    double area = 0.0;
    for (std::size_t first = 0; first + 2 < mesh.Indices.size(); first += 3)
        area += Corners(mesh, first).Area();
    std::vector<SurfacePoint> points;
    if (area <= 0.0 || count == 0)
        return points;

    // Steps whose multiples fill a square evenly.
    constexpr double kAcross = 0.7548776662466927;
    constexpr double kDown = 0.5698402909980532;
    const double each = area / static_cast<double>(count);
    double owed = each * 0.5;
    double whole = 0.0;
    for (std::size_t first = 0; first + 2 < mesh.Indices.size(); first += 3)
    {
        const Corners corners(mesh, first);
        for (owed += corners.Area(); owed >= each; owed -= each)
        {
            const auto made = static_cast<double>(points.size() + 1);
            points.push_back(corners.At(std::modf(made * kAcross, &whole), std::modf(made * kDown, &whole)));
        }
    }
    return points;
}
