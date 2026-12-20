#include <gtest/gtest.h>

#include <math/PositionSpacing.h>

TEST(PositionSpacing, StoredNumbersLieTwiceAsFarApartEachTimeTheDistanceDoubles)
{
    struct Case
    {
        float Metres;
        float Spacing;
    };
    const Case cases[] = {
        { 1.0f, 0x1p-23f }, { 200.0f, 0x1p-16f }, { 256.0f, 0x1p-15f }, { 4000.0f, 0x1p-12f }, { 8000.0f, 0x1p-11f },
    };
    for (const Case& expected : cases)
        EXPECT_EQ(StoredNumberSpacing(expected.Metres), expected.Spacing) << expected.Metres;
}

TEST(PositionSpacing, ThePositionsFarthestAxisAndItsReachSetTheSpacing)
{
    EXPECT_EQ(PositionSpacing(Vec3d(3.0f, -300.0f, 5.0f)), StoredNumberSpacing(300.0f));
    EXPECT_EQ(PositionSpacing(Vec3d(3.0f, -300.0f, 5.0f), 300.0f), StoredNumberSpacing(600.0f));
    EXPECT_EQ(PositionSpacing(Vec3d::Zero()), StoredNumberSpacing(0.0f));
}
