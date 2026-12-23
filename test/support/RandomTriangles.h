#pragma once

#include <math/geometry/3d/Triangle3d.h>

#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

// The same triangles every run, a few metres across, within `reach` metres of the origin on each axis. Every
// seventh has corners on whole metres, so many share planes, and there are some with no area and some that
// are a point.
class RandomTriangles
{
public:
    [[nodiscard]] float Between(float low, float high)
    {
        return low + (high - low) * static_cast<float>(Engine() >> 8) / 16777216.0f;
    }

    [[nodiscard]] Vec3d Within(float reach)
    {
        const float x = Between(-reach, reach);
        const float y = Between(-reach, reach);
        const float z = Between(-reach, reach);
        return Vec3d(x, y, z);
    }

    [[nodiscard]] std::vector<Triangle3d> Make(std::size_t count, float reach)
    {
        std::vector<Triangle3d> triangles;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Vec3d corner = Within(reach);
            Triangle3d triangle{ corner, corner + Within(2.0f), corner + Within(2.0f) };
            if (i % 7 == 0)
                triangle = { OnWholeMetres(triangle.V0), OnWholeMetres(triangle.V1), OnWholeMetres(triangle.V2) };
            if (i % 11 == 0)
                triangle.V2 = triangle.V1;
            if (i % 13 == 0)
                triangle.V1 = triangle.V2 = triangle.V0;
            triangles.push_back(triangle);
        }
        return triangles;
    }

private:
    static Vec3d OnWholeMetres(const Vec3d& point)
    {
        return Vec3d(std::round(point.X), std::round(point.Y), std::round(point.Z));
    }

    std::mt19937 Engine{ 20261223 };
};
