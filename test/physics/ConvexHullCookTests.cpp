// The convex hull the cook makes for a brush's simplified collision: closed,
// wound outward, standing on the input points to the bit.

#include <gtest/gtest.h>

#ifdef SENCHA_ENABLE_COOK

#include <assets/cook/CollisionShapeCook.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace
{
std::vector<Vec3d> Cube(float half)
{
    std::vector<Vec3d> points;
    for (const float x : { -half, half })
        for (const float y : { -half, half })
            for (const float z : { -half, half })
                points.emplace_back(x, y, z);
    return points;
}

bool IsInputPoint(const Vec3d& corner, const std::vector<Vec3d>& points)
{
    return std::ranges::any_of(points, [&](const Vec3d& p) {
        return std::bit_cast<std::uint32_t>(p.X) == std::bit_cast<std::uint32_t>(corner.X)
            && std::bit_cast<std::uint32_t>(p.Y) == std::bit_cast<std::uint32_t>(corner.Y)
            && std::bit_cast<std::uint32_t>(p.Z) == std::bit_cast<std::uint32_t>(corner.Z);
    });
}

// Six times the enclosed volume: positive when every triangle faces outward.
double SignedVolume6(const std::vector<Vec3d>& triangles)
{
    double volume = 0.0;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3)
        volume += static_cast<double>(triangles[i].Dot(triangles[i + 1].Cross(triangles[i + 2])));
    return volume;
}

// Closed: every directed edge is met once the other way round.
bool Closed(const std::vector<Vec3d>& triangles)
{
    using Key = std::tuple<float, float, float, float, float, float>;
    std::map<Key, int> edges;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3)
        for (std::size_t e = 0; e < 3; ++e)
        {
            const Vec3d& a = triangles[i + e];
            const Vec3d& b = triangles[i + (e + 1) % 3];
            ++edges[{ a.X, a.Y, a.Z, b.X, b.Y, b.Z }];
            --edges[{ b.X, b.Y, b.Z, a.X, a.Y, a.Z }];
        }
    return std::ranges::all_of(edges, [](const auto& edge) { return edge.second == 0; });
}
} // namespace

TEST(ConvexHullCook, ACubesCornersMakeTwelveOutwardTriangles)
{
    const std::vector<Vec3d> points = Cube(1.0f);
    std::string error;
    const std::vector<Vec3d> hull = CookConvexHullTriangles(points, &error);
    ASSERT_FALSE(hull.empty()) << error;
    EXPECT_EQ(hull.size(), 12u * 3u);
    EXPECT_TRUE(Closed(hull));
    EXPECT_NEAR(SignedVolume6(hull) / 6.0, 8.0, 1e-4);
    for (const Vec3d& corner : hull)
        EXPECT_TRUE(IsInputPoint(corner, points));
}

TEST(ConvexHullCook, PointsInsideTheHullAndOnItsFacesAreLeftOut)
{
    // A step's corners, its outline turned into a ramp: the hull of an L.
    std::vector<Vec3d> points = Cube(1.0f);
    points.emplace_back(0.0f, 0.0f, 0.0f);
    points.emplace_back(0.25f, -0.5f, 0.125f);
    points.emplace_back(0.0f, 1.0f, 0.0f);
    points.emplace_back(0.37f, 0.81f, 1.0f);
    const std::vector<Vec3d> hull = CookConvexHullTriangles(points);
    ASSERT_FALSE(hull.empty());
    EXPECT_TRUE(Closed(hull));
    EXPECT_NEAR(SignedVolume6(hull) / 6.0, 8.0, 1e-4);
    const std::vector<Vec3d> corners = Cube(1.0f);
    for (const Vec3d& corner : hull)
        EXPECT_TRUE(IsInputPoint(corner, corners)) << corner.X << ", " << corner.Y << ", " << corner.Z;
}

TEST(ConvexHullCook, AStaircaseBecomesARampOverItsSteps)
{
    // Three steps, each 1 deep and 1 high, 2 wide.
    std::vector<Vec3d> points;
    for (int step = 0; step < 3; ++step)
        for (const float z : { 0.0f, 2.0f })
            for (const auto& [x, y] : { std::pair{ step, 0 }, std::pair{ step + 1, 0 }, std::pair{ step, step + 1 },
                                        std::pair{ step + 1, step + 1 } })
                points.emplace_back(static_cast<float>(x), static_cast<float>(y), z);
    const std::vector<Vec3d> hull = CookConvexHullTriangles(points);
    ASSERT_FALSE(hull.empty());
    EXPECT_TRUE(Closed(hull));
    EXPECT_GT(SignedVolume6(hull), 0.0);
    // The steps hold 1 + 2 + 3 = 6 square units of profile; the ramp over their
    // noses adds the triangles between them.
    EXPECT_GT(SignedVolume6(hull) / 6.0, 6.0 * 2.0);
    for (const Vec3d& corner : hull)
        EXPECT_TRUE(IsInputPoint(corner, points));
}

TEST(ConvexHullCook, PointsThatEncloseNoVolumeAreRefused)
{
    const std::vector<std::vector<Vec3d>> flat = {
        {},
        { Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(0, 1, 0) },
        { Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(1, 0, 1), Vec3d(0, 0, 1), Vec3d(0.5f, 0, 0.5f) },
        { Vec3d(0, 0, 0), Vec3d(1, 1, 1), Vec3d(2, 2, 2), Vec3d(3, 3, 3) },
        { Vec3d(1, 2, 3), Vec3d(1, 2, 3), Vec3d(1, 2, 3), Vec3d(1, 2, 3) },
    };
    for (const std::vector<Vec3d>& points : flat)
    {
        std::string error;
        EXPECT_TRUE(CookConvexHullTriangles(points, &error).empty()) << points.size();
        EXPECT_FALSE(error.empty());
    }
}

#endif
