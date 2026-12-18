#include <gtest/gtest.h>

#include <math/ClipDepth.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
float ConstantIn(const std::string& glsl, const std::string& name)
{
    const std::string declaration = "const float " + name + " = ";
    const std::size_t at = glsl.find(declaration);
    EXPECT_NE(at, std::string::npos) << name;
    return at == std::string::npos ? -1.0f : std::stof(glsl.substr(at + declaration.size()));
}
} // namespace

TEST(ClipDepth, TheShadersSpellTheSamePlanes)
{
    std::ifstream file(std::filesystem::path(SENCHA_REPO_ROOT) / "engine/shaders/clip_depth.glsli");
    ASSERT_TRUE(file.is_open());
    std::stringstream glsl;
    glsl << file.rdbuf();
    EXPECT_EQ(ConstantIn(glsl.str(), "NEAR_PLANE_DEPTH"), kNearPlaneDepth);
    EXPECT_EQ(ConstantIn(glsl.str(), "FAR_PLANE_DEPTH"), kFarPlaneDepth);
}

TEST(ClipDepth, OrdersDepthsFromTheNearPlaneToTheFarPlane)
{
    EXPECT_TRUE(IsNearerDepth(kNearPlaneDepth, kFarPlaneDepth));
    EXPECT_FALSE(IsNearerDepth(0.5f, 0.5f));
    EXPECT_TRUE(IsBetweenDepthPlanes(kNearPlaneDepth));
    EXPECT_TRUE(IsBetweenDepthPlanes(kFarPlaneDepth));
    EXPECT_FALSE(IsBetweenDepthPlanes(1.001f));
    EXPECT_FALSE(IsBetweenDepthPlanes(-0.001f));
}
