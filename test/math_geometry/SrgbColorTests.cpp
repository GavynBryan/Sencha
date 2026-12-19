#include <math/SrgbColor.h>

#include <gtest/gtest.h>

TEST(SrgbColor, ConvertsTheStandardsKnownValues)
{
    EXPECT_FLOAT_EQ(SrgbToLinear(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(SrgbToLinear(1.0f), 1.0f);
    EXPECT_NEAR(SrgbToLinear(0.5f), 0.214041f, 1.0e-6f);
    EXPECT_NEAR(LinearToSrgb(0.214041f), 0.5f, 1.0e-5f);
    // The straight piece near black, and where it meets the curve.
    EXPECT_FLOAT_EQ(SrgbToLinear(0.04f), 0.04f / 12.92f);
    EXPECT_NEAR(SrgbToLinear(0.04045f), SrgbToLinear(0.04046f), 1.0e-5f);
}

TEST(SrgbColor, EveryByteComesBackAsItself)
{
    for (int byte = 0; byte <= 255; ++byte)
    {
        const float srgb = static_cast<float>(byte) / 255.0f;
        EXPECT_NEAR(LinearToSrgb(SrgbToLinear(srgb)) * 255.0f, static_cast<float>(byte), 0.01f);
    }
}

TEST(SrgbColor, AHexColorIsRedGreenBlue)
{
    const Vec4 color = SrgbHexToLinear(0xFF8000, 0.25f);
    EXPECT_FLOAT_EQ(color.X, 1.0f);
    EXPECT_NEAR(color.Y, 0.215861f, 1.0e-6f);
    EXPECT_FLOAT_EQ(color.Z, 0.0f);
    EXPECT_FLOAT_EQ(color.W, 0.25f);
}
