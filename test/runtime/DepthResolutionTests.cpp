#include "ProjectedDepth.h"

#include <gtest/gtest.h>

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <math/Angle.h>
#include <render/CameraProjection.h>

#include <cmath>

// How far apart two surfaces must stand for the depth buffer to tell them apart:
// docs/renderer/depth.md, "Resolution".

using namespace ProjectedDepth;

namespace
{
struct Planes
{
    const char* Who;
    float Near;
    float Far;
};

constexpr Planes kGame{ "the game's planes", 0.1f, 1000.0f };
// EditorCamera's.
constexpr Planes kKyusu{ "Kyusu's planes", 0.01f, 10000.0f };

Mat4 PerspectiveOf(const Planes& planes)
{
    return MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, planes.Near, planes.Far);
}

// Metres between one depth a 32-bit float holds and the next nearer one, `distance` along the view axis.
double MetresPerDepthStep(const Mat4& projection, double distance)
{
    const auto depth = [&](double z) { return (projection[2][3] - projection[2][2] * z) / (projection[3][3] - projection[3][2] * z); };
    const auto stored = static_cast<float>(depth(distance));
    const double step = std::nextafter(stored, kNearPlaneDepth) - stored;
    const double perMetre = (depth(distance * 0.999) - depth(distance * 1.001)) / (distance * 0.002);
    return step / perMetre;
}

// Over how many views a wall `apart` metres nearer than a longer one does not draw in front of it.
int ViewsThatMisorder(const Planes& planes, float distance, float apart)
{
    const Mat4 projection = PerspectiveOf(planes);
    int misordered = 0;
    for (int step = 0; step < 400; ++step)
    {
        const float turn = 0.0013f * static_cast<float>(step) - 0.26f;
        const Vec3d eye{ 0.0f, 1.6f, 0.0f };
        const CameraRenderData camera = LookingAt(projection, eye, eye + Vec3d{ std::sin(turn), 0.1f * turn, -std::cos(turn) });
        const float x = distance * std::tan(turn);
        const auto wallAt = [&](float z, float half) {
            return Triangle{ Vec3d{ x - half, 1.6f - half, z }, Vec3d{ x + half, 1.6f - half, z }, Vec3d{ x, 1.6f + half, z } };
        };
        const auto depth = [&](const Triangle& wall) {
            return static_cast<float>(At(camera, wall, Vec2d{ 0.0f, 0.0f }, ClipFromEye));
        };
        if (!IsNearerDepth(depth(wallAt(-distance + apart, 4.0f)), depth(wallAt(-distance, 60.0f))))
            ++misordered;
    }
    return misordered;
}
} // namespace

TEST(DepthResolution, SurfacesAMillimetreApartAHundredMetresOutKeepTheirOrder)
{
    for (const Planes& planes : { kGame, kKyusu })
        EXPECT_EQ(ViewsThatMisorder(planes, 100.0f, 0.001f), 0) << planes.Who;
}

TEST(DepthResolution, SurfacesACentimetreApartAKilometreOutKeepTheirOrder)
{
    // The game's far plane stands at a kilometre, so its walls stand just inside it.
    EXPECT_EQ(ViewsThatMisorder(kGame, 960.0f, 0.01f), 0);
    EXPECT_EQ(ViewsThatMisorder(kKyusu, 1000.0f, 0.01f), 0);
}

TEST(DepthResolution, OneDepthStepInMetres)
{
    struct Case
    {
        Planes View;
        double Distance;
        double MostMillimetres;
    };
    for (const Case& c : { Case{ kGame, 3.0, 0.0004 }, Case{ kGame, 100.0, 0.006 }, Case{ kGame, 960.0, 0.04 },
                           Case{ kKyusu, 3.0, 0.0003 }, Case{ kKyusu, 100.0, 0.008 }, Case{ kKyusu, 1000.0, 0.1 },
                           Case{ kKyusu, 9000.0, 1.0 } })
    {
        const double millimetres = MetresPerDepthStep(PerspectiveOf(c.View), c.Distance) * 1000.0;
        EXPECT_GT(millimetres, 0.0);
        EXPECT_LT(millimetres, c.MostMillimetres) << c.View.Who << " at " << c.Distance << " m";
    }
}

TEST(DepthState, TheComparisonTheClearAndTheBiasAgreeWithTheProjection)
{
    const auto passes = [](float depth, float held) {
        return kNearestWins == VK_COMPARE_OP_GREATER_OR_EQUAL && depth >= held;
    };
    const auto depthAt = [](const Mat4& projection, float distance) {
        const Vec4 clip = projection * Vec4{ 0.0f, 0.0f, -distance, 1.0f };
        return clip.Z / clip.W;
    };
    for (const Mat4& projection : { PerspectiveOf(kGame), MakeVulkanOrthographic(-4.0f, 4.0f, -3.0f, 3.0f, 0.1f, 1000.0f) })
    {
        EXPECT_TRUE(passes(depthAt(projection, 5.0f), depthAt(projection, 6.0f)));
        EXPECT_FALSE(passes(depthAt(projection, 6.0f), depthAt(projection, 5.0f)));
        EXPECT_TRUE(passes(depthAt(projection, 5.0f), depthAt(projection, 5.0f))) << "the later of two at one depth";
        EXPECT_TRUE(passes(depthAt(projection, 999.0f), kClearToFarPlane.depth));
        EXPECT_FALSE(passes(depthAt(projection, 5.0f) + 0.001f * kAwayFromEye, depthAt(projection, 5.0f)));
    }
    EXPECT_LT(ViewportOver(VkExtent2D{ 8, 8 }).minDepth, ViewportOver(VkExtent2D{ 8, 8 }).maxDepth);
}

namespace
{
// The depth the rasterizer gives a fragment of `depth`: it adds its bias, `unit` times over.
float DepthAfterBias(float depth, const GraphicsPipelineDesc& desc, float unit)
{
    const RasterDepthBias bias = RasterDepthBiasOf(desc);
    return depth + (bias.Constant + bias.Slope) * unit;
}
} // namespace

TEST(DepthState, ABiasAwayFromTheEyeMovesDepthFartherAndTowardItNearer)
{
    GraphicsPipelineDesc shadowStyle;
    shadowStyle.DepthBiasEnable = true;
    shadowStyle.DepthBiasConstantAwayFromEye = 2.0f;
    shadowStyle.DepthBiasSlopeAwayFromEye = 1.5f;
    GraphicsPipelineDesc overlayStyle = shadowStyle;
    overlayStyle.DepthBiasConstantAwayFromEye = -4.0f;
    overlayStyle.DepthBiasSlopeAwayFromEye = -1.0f;

    const GraphicsPipelineDesc surface = LinkedViewSurfacePipelineState(LinkedViewSurfaceNearPlane::Clamp);

    for (const Mat4& projection : { PerspectiveOf(kGame), MakeVulkanOrthographic(-4.0f, 4.0f, -3.0f, 3.0f, 0.1f, 1000.0f) })
    {
        const Vec4 clip = projection * Vec4{ 0.0f, 0.0f, -5.0f, 1.0f };
        const float depth = clip.Z / clip.W;
        EXPECT_TRUE(IsNearerDepth(depth, DepthAfterBias(depth, shadowStyle, 1.0e-3f)));
        EXPECT_TRUE(IsNearerDepth(DepthAfterBias(depth, overlayStyle, 1.0e-3f), depth));
        EXPECT_TRUE(IsNearerDepth(DepthAfterBias(depth, surface, 1.0e-3f), depth)) << "the linked-view surface";
    }
}
