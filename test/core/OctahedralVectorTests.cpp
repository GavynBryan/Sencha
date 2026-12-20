// Directions packed onto the octahedron come back within a twentieth of a
// degree, whatever their length or octant, and the axes come back exactly.

#include <math/OctahedralVector.h>

#include <gtest/gtest.h>

#include <cmath>

TEST(OctahedralVector, EveryDirectionComesBackWithinItsPrecision)
{
    // The sine of a twentieth of a degree, read from the cross product, which
    // keeps its precision at small angles where a dot product's runs out.
    const float within = std::sin(0.05f * 3.14159265f / 180.0f);
    int checked = 0;
    for (float x = -1.0f; x <= 1.0f; x += 0.25f)
        for (float y = -1.0f; y <= 1.0f; y += 0.25f)
            for (float z = -1.0f; z <= 1.0f; z += 0.25f)
            {
                const Vec3d direction(x, y, z);
                if (direction.SqrMagnitude() < 1e-6f)
                    continue;
                const Vec3d back = UnpackOctahedral(PackOctahedral(direction * 7.5f));
                EXPECT_NEAR(back.Magnitude(), 1.0f, 1e-5f);
                EXPECT_LE(back.Cross(direction.Normalized()).Magnitude(), within) << x << ", " << y << ", " << z;
                EXPECT_GT(back.Dot(direction), 0.0f);
                ++checked;
            }
    EXPECT_EQ(checked, 9 * 9 * 9 - 1);
}

TEST(OctahedralVector, TheAxesComeBackExactlyAndZeroIsPlusZ)
{
    for (const Vec3d axis : { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(-1.0f, 0.0f, 0.0f), Vec3d(0.0f, 1.0f, 0.0f),
                              Vec3d(0.0f, -1.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f), Vec3d(0.0f, 0.0f, -1.0f) })
        EXPECT_EQ(UnpackOctahedral(PackOctahedral(axis)), axis);
    EXPECT_EQ(PackOctahedral(Vec3d::Up()), 4094u << 12 | 2047u) << "x lowest, nothing over 24 bits";
    EXPECT_EQ(UnpackOctahedral(PackOctahedral(Vec3d::Zero())), Vec3d(0.0f, 0.0f, 1.0f));
}
