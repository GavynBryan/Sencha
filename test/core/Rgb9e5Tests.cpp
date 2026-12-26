#include <gtest/gtest.h>

#include <math/Rgb9e5.h>

#include <algorithm>

TEST(Rgb9e5, BlackPacksToZero)
{
    EXPECT_EQ(EncodeRgb9e5(Vec3d(0.0f, 0.0f, 0.0f)), 0u);
}

TEST(Rgb9e5, RoundTripsWithinQuantization)
{
    for (const Vec3d& color : { Vec3d(1.5f, 0.75f, 0.25f), Vec3d(0.0631f, 0.0592f, 0.0305f),
                                Vec3d(15.9f, 14.9f, 7.7f), Vec3d(0.9999f, 0.0f, 0.5f) })
    {
        const Vec3d decoded = DecodeRgb9e5(EncodeRgb9e5(color));
        const float step = std::max(color.X, std::max(color.Y, color.Z)) / 256.0f;
        EXPECT_NEAR(decoded.X, color.X, step);
        EXPECT_NEAR(decoded.Y, color.Y, step);
        EXPECT_NEAR(decoded.Z, color.Z, step);
    }
}

TEST(Rgb9e5, ClampsToWhatItHolds)
{
    const Vec3d decoded = DecodeRgb9e5(EncodeRgb9e5(Vec3d(1.0e6f, 1.0e6f, -1.0f)));
    EXPECT_NEAR(decoded.X, kRgb9e5Max, 1.0f);
    EXPECT_NEAR(decoded.Y, kRgb9e5Max, 1.0f);
    EXPECT_EQ(decoded.Z, 0.0f);
}
