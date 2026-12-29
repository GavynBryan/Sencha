#include <render/MaterialFade.h>

#include <gtest/gtest.h>

#include <array>

namespace
{
constexpr MaterialShaderId kLamp{ 3 };

Material Lamp(const Vec4& light, float rest)
{
    Material lamp;
    lamp.EmissiveFactor = light;
    lamp.Shader = kLamp;
    lamp.ShaderParams[0] = Vec4(rest, 0.0f, 0.0f, 0.0f);
    return lamp;
}

struct Fades : testing::Test
{
    MaterialCache Materials;
    MaterialSetCache Sets{ &Materials };
    MaterialHandle Blue = Materials.Register("blue", Lamp(Vec4(0.0f, 0.0f, 1.0f, 0.0f), 0.0f));
    MaterialHandle Red = Materials.Register("red", Lamp(Vec4(1.0f, 0.0f, 0.0f, 0.0f), 1.0f));
    MaterialFade Fade{ Materials, Sets, std::array{ Blue } };

    const Material& Shown() { return *Materials.Get(Sets.Get(Fade.Set())->front()); }
};
}

TEST_F(Fades, GoesFromOneMaterialToTheOtherOverItsSeconds)
{
    EXPECT_EQ(Shown().EmissiveFactor.Z, 1.0f);
    const MaterialSetHandle worn = Fade.Set();
    Fade.To(std::array{ Red }, 1.0f);
    EXPECT_EQ(Shown().EmissiveFactor.Z, 1.0f) << "it starts from what it showed";
    Fade.Advance(0.5f);
    EXPECT_NEAR(Shown().EmissiveFactor.X, 0.5f, 1e-5f);
    EXPECT_NEAR(Shown().EmissiveFactor.Z, 0.5f, 1e-5f);
    EXPECT_NEAR(Shown().ShaderParams[0].X, 0.5f, 1e-5f);
    Fade.Advance(5.0f);
    EXPECT_EQ(Shown().EmissiveFactor.X, 1.0f);
    EXPECT_EQ(Shown().EmissiveFactor.Z, 0.0f);
    EXPECT_EQ(Fade.Set(), worn);
}

TEST_F(Fades, OneCutShortByAnotherGoesOnFromWhereItWas)
{
    Fade.To(std::array{ Red }, 1.0f);
    Fade.Advance(0.5f);
    Fade.To(std::array{ Blue }, 1.0f);
    EXPECT_NEAR(Shown().EmissiveFactor.X, 0.5f, 1e-5f);
    Fade.Advance(1.0f);
    EXPECT_EQ(Shown().EmissiveFactor.X, 0.0f);
}

TEST_F(Fades, TakesNoTimeWhereItIsGivenNone)
{
    Fade.To(std::array{ Red }, 0.0f);
    EXPECT_EQ(Shown().EmissiveFactor.X, 1.0f);
}

TEST_F(Fades, ShowsATargetReloadedAfterItArrived)
{
    ASSERT_TRUE(Materials.ReloadInPlace("blue", Lamp(Vec4(0.0f, 1.0f, 0.0f, 0.0f), 0.0f), {}));
    Fade.Advance(0.0f);
    EXPECT_EQ(Shown().EmissiveFactor.Y, 1.0f);
}

TEST_F(Fades, HoldsItsTargetAndLeavesNothingBehind)
{
    std::size_t before = 0, after = 0;
    Materials.ForEach([&](const Material&) { ++before; });
    {
        MaterialFade other(Materials, Sets, std::array{ Red });
        Materials.Destroy(Red);
        other.Advance(0.0f);
        EXPECT_NE(Materials.Get(Red), nullptr);
    }
    Materials.ForEach([&](const Material&) { ++after; });
    EXPECT_EQ(after, before - 1) << "red and the copy of it are gone";
}

TEST(MaterialBetween, TakesWhatCannotBeBetweenFromTheTarget)
{
    Material from = Lamp(Vec4(1.0f, 0.0f, 0.0f, 0.0f), 1.0f);
    Material to = Lamp(Vec4(0.0f, 1.0f, 0.0f, 0.0f), 0.0f);
    from.BaseColorTextureIndex = 4;
    to.BaseColorTextureIndex = 9;
    to.AlphaMode = MaterialAlphaMode::Blend;
    to.Shader = MaterialShaderId{ 5 };
    const Material between = MaterialBetween(from, to, 0.25f);
    EXPECT_EQ(between.BaseColorTextureIndex, 9u);
    EXPECT_EQ(between.AlphaMode, MaterialAlphaMode::Blend);
    EXPECT_EQ(between.Shader, to.Shader);
    EXPECT_EQ(between.ShaderParams[0].X, 0.0f) << "another shader's parameters mean something else";
    EXPECT_NEAR(between.EmissiveFactor.X, 0.75f, 1e-5f);
}
