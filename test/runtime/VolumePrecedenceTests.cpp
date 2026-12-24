#include <render/VolumePrecedence.h>

#include <gtest/gtest.h>

TEST(VolumePrecedence, GoesByPriorityThenSizeThenIndex)
{
    constexpr VolumePrecedence kRoom{ .Priority = 0, .CubicMetres = 100.0f, .StableIndex = 3 };

    constexpr VolumePrecedence kLargerOfHigherPriority{ .Priority = 1, .CubicMetres = 500.0f, .StableIndex = 9 };
    EXPECT_TRUE(kLargerOfHigherPriority.GoesBefore(kRoom));
    EXPECT_FALSE(kRoom.GoesBefore(kLargerOfHigherPriority));

    constexpr VolumePrecedence kSmaller{ .Priority = 0, .CubicMetres = 10.0f, .StableIndex = 9 };
    EXPECT_TRUE(kSmaller.GoesBefore(kRoom));
    EXPECT_FALSE(kRoom.GoesBefore(kSmaller));

    constexpr VolumePrecedence kEarlier{ .Priority = 0, .CubicMetres = 100.0f, .StableIndex = 2 };
    EXPECT_TRUE(kEarlier.GoesBefore(kRoom));
    EXPECT_FALSE(kRoom.GoesBefore(kEarlier));

    EXPECT_FALSE(kRoom.GoesBefore(kRoom));
}

TEST(VolumePrecedence, ANegativePriorityYieldsToAnyVolumeWithout)
{
    constexpr VolumePrecedence kYielding{ .Priority = -1, .CubicMetres = 1.0f };
    constexpr VolumePrecedence kPlain{ .Priority = 0, .CubicMetres = 1000.0f };
    EXPECT_TRUE(kPlain.GoesBefore(kYielding));
    EXPECT_FALSE(kYielding.GoesBefore(kPlain));
}
