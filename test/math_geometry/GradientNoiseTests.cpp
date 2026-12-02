#include <math/GradientNoise.h>

#include <gtest/gtest.h>

#include <cmath>

TEST(GradientNoise, IsZeroAtEveryWholeNumberAndBoundedBetween)
{
    for (int lattice = -50; lattice <= 50; ++lattice)
        EXPECT_EQ(GradientNoise(7, 2, lattice), 0.0) << lattice;
    double largest = 0.0;
    for (int step = -5000; step <= 5000; ++step)
    {
        const double value = GradientNoise(7, 2, step * 0.0137);
        EXPECT_LE(std::abs(value), 1.0);
        largest = std::max(largest, std::abs(value));
    }
    EXPECT_GT(largest, 0.25) << "it wanders, not just sits near zero";
}

TEST(GradientNoise, IsContinuousAcrossTheLattice)
{
    for (int lattice = -10; lattice <= 10; ++lattice)
    {
        const double below = GradientNoise(3, 0, lattice - 1.0e-7);
        const double above = GradientNoise(3, 0, lattice + 1.0e-7);
        EXPECT_NEAR(below, above, 1.0e-5) << lattice;
    }
}

TEST(GradientNoise, EachSeedAndChannelIsItsOwnCurveAndRepeats)
{
    const double x = 2.37;
    EXPECT_EQ(GradientNoise(11, 1, x), GradientNoise(11, 1, x));
    EXPECT_NE(GradientNoise(11, 1, x), GradientNoise(12, 1, x));
    EXPECT_NE(GradientNoise(11, 1, x), GradientNoise(11, 2, x));
}

TEST(GradientNoise, AChangeIsTheDifferenceOfTwoValuesExactly)
{
    for (const double from : { -3.7, -0.2, 0.0, 0.41, 5.999 })
        for (const double step : { 0.0, 0.01, 0.3, 1.5 })
            EXPECT_EQ(GradientNoiseChange(9, 1, from, from + step),
                      GradientNoise(9, 1, from + step) - GradientNoise(9, 1, from))
                << from << " + " << step;
}
