#include <math/spatial/GridTransform3d.h>
#include <render/RenderLight.h>

#include <gtest/gtest.h>

namespace
{
    // Mirrors the shader: uvw = worldPos * scale + bias.
    Vec3d HeaderUvw(const GpuProbeVolume& header, const Vec3d& world)
    {
        return Vec3d(world.X * header.ScaleChannelBase.X + header.BiasPriority.X,
                     world.Y * header.ScaleChannelBase.Y + header.BiasPriority.Y,
                     world.Z * header.ScaleChannelBase.Z + header.BiasPriority.Z);
    }

    bool HeaderCovers(const GpuProbeVolume& header, const Vec3d& world)
    {
        const Vec3d uvw = HeaderUvw(header, world);
        return uvw.X >= header.UvwMinVolume.X && uvw.X <= header.UvwMaxStableIndex.X
            && uvw.Y >= header.UvwMinVolume.Y && uvw.Y <= header.UvwMaxStableIndex.Y
            && uvw.Z >= header.UvwMinVolume.Z && uvw.Z <= header.UvwMaxStableIndex.Z;
    }

    // Mirrors the rasterizer: a pixel's position is a weighted sum of its triangle's corners.
    Vec3d InterpolatedPosition(const Vec3d& a, const Vec3d& b, const Vec3d& c, float u, float v)
    {
        return a * u + b * v + c * (1.0f - u - v);
    }

    int UncoveredPixels(const GpuProbeVolume& header, const Vec3d& a, const Vec3d& b, const Vec3d& c)
    {
        constexpr int kSteps = 101;
        int uncovered = 0;
        for (int i = 1; i < kSteps; ++i)
            for (int j = 1; i + j < kSteps; ++j)
                uncovered += !HeaderCovers(header, InterpolatedPosition(a, b, c,
                    static_cast<float>(i) / kSteps, static_cast<float>(j) / kSteps));
        return uncovered;
    }
}

TEST(ProbeVolumeHeader, MapsLatticeCornersToTexelCenters)
{
    GridTransform3d grid;
    grid.Origin = Vec3d(-4.0f, 1.0f, 2.0f);
    grid.CellSize = 2.0f;
    grid.DimsX = 5;
    grid.DimsY = 3;
    grid.DimsZ = 4;

    const GpuProbeVolume header = MakeGpuProbeVolume(grid, 7, 2, 3);

    // First lattice point lands on the first texel center; the last point lands
    // on the last texel center.
    const Vec3d atOrigin = HeaderUvw(header, grid.Origin);
    EXPECT_NEAR(atOrigin.X, 0.5f / 5.0f, 1e-6f);
    EXPECT_NEAR(atOrigin.Y, 0.5f / 3.0f, 1e-6f);
    EXPECT_NEAR(atOrigin.Z, 0.5f / 4.0f, 1e-6f);

    const Vec3d last = grid.PointPosition(4, 2, 3);
    const Vec3d atLast = HeaderUvw(header, last);
    EXPECT_NEAR(atLast.X, 4.5f / 5.0f, 1e-6f);
    EXPECT_NEAR(atLast.Y, 2.5f / 3.0f, 1e-6f);
    EXPECT_NEAR(atLast.Z, 3.5f / 4.0f, 1e-6f);

    // A mid-lattice point maps to its own texel center: sampling there reads
    // that probe exactly, no neighbor bleed.
    const Vec3d mid = grid.PointPosition(2, 1, 1);
    const Vec3d atMid = HeaderUvw(header, mid);
    EXPECT_NEAR(atMid.X, 2.5f / 5.0f, 1e-6f);
    EXPECT_NEAR(atMid.Y, 1.5f / 3.0f, 1e-6f);
    EXPECT_NEAR(atMid.Z, 1.5f / 4.0f, 1e-6f);
}

class ProbeVolumeEdge : public ::testing::TestWithParam<float>
{
protected:
    const float CellSize = GetParam();
};

INSTANTIATE_TEST_SUITE_P(CellSizes, ProbeVolumeEdge, ::testing::Values(0.25f, 1.0f, 4.0f));

TEST_P(ProbeVolumeEdge, CoversEveryPixelOfASurfaceLyingOnIt)
{
    for (const float distance : { 0.0f, 100.0f, 1000.0f, 4000.0f, 16000.0f })
    {
        SCOPED_TRACE(distance);
        GridTransform3d grid;
        grid.CellSize = CellSize;
        grid.Origin = Vec3d(distance, distance, distance);
        grid.DimsX = 9;
        grid.DimsY = 5;
        grid.DimsZ = 7;
        const GpuProbeVolume header = MakeGpuProbeVolume(grid, 0, 0, 0);

        const Vec3d low = grid.PointPosition(0, 0, 0);
        const Vec3d high = grid.PointPosition(8, 4, 6);
        const Vec3d lowX(low.X, high.Y, high.Z), lowY(high.X, low.Y, high.Z), lowZ(high.X, high.Y, low.Z);
        const Vec3d highX(high.X, low.Y, low.Z), highY(low.X, high.Y, low.Z), highZ(low.X, low.Y, high.Z);
        EXPECT_EQ(UncoveredPixels(header, low, highY, highZ), 0) << "low X wall";
        EXPECT_EQ(UncoveredPixels(header, low, highX, highZ), 0) << "floor";
        EXPECT_EQ(UncoveredPixels(header, low, highX, highY), 0) << "low Z wall";
        EXPECT_EQ(UncoveredPixels(header, high, lowY, lowZ), 0) << "high X wall";
        EXPECT_EQ(UncoveredPixels(header, high, lowX, lowZ), 0) << "ceiling";
        EXPECT_EQ(UncoveredPixels(header, high, lowX, lowY), 0) << "high Z wall";
    }
}

TEST_P(ProbeVolumeEdge, DoesNotReachThroughAThinWall)
{
    GridTransform3d grid;
    grid.CellSize = CellSize;
    grid.DimsX = grid.DimsY = grid.DimsZ = 5;
    const GpuProbeVolume header = MakeGpuProbeVolume(grid, 0, 0, 0);

    constexpr float kThinWall = 0.02f;
    const Vec3d middle = grid.PointPosition(2, 2, 2);
    const Vec3d high = grid.PointPosition(4, 4, 4);
    EXPECT_TRUE(HeaderCovers(header, middle));
    for (int axis = 0; axis < 3; ++axis)
    {
        Vec3d behindLowWall = middle;
        behindLowWall[axis] = -kThinWall;
        EXPECT_FALSE(HeaderCovers(header, behindLowWall)) << "axis " << axis;
        Vec3d behindHighWall = middle;
        behindHighWall[axis] = high[axis] + kThinWall;
        EXPECT_FALSE(HeaderCovers(header, behindHighWall)) << "axis " << axis;
    }
}

TEST(ProbeVolumeHeader, CarriesSelectionFieldsAndChannelBase)
{
    GridTransform3d grid;
    grid.Origin = Vec3d(0.0f, 0.0f, 0.0f);
    grid.CellSize = 1.0f;
    grid.DimsX = 3;
    grid.DimsY = 3;
    grid.DimsZ = 3;

    const GpuProbeVolume header = MakeGpuProbeVolume(grid, -2, 5, 4);

    // Slot 4 begins at binding element 12 (three channel textures per slot).
    EXPECT_FLOAT_EQ(header.ScaleChannelBase.W, 12.0f);
    EXPECT_FLOAT_EQ(header.BiasPriority.W, -2.0f);
    EXPECT_FLOAT_EQ(header.UvwMaxStableIndex.W, 5.0f);
    // 3 points per axis at cell 1 span a 2x2x2 world box.
    EXPECT_FLOAT_EQ(header.UvwMinVolume.W, 8.0f);
}

TEST(ProbeVolumeHeader, LightSetCapsProbeVolumes)
{
    RenderLightSet lights;
    lights.Reset();

    GridTransform3d grid;
    grid.DimsX = grid.DimsY = grid.DimsZ = 2;
    const GpuProbeVolume header = MakeGpuProbeVolume(grid, 0, 0, 0);

    for (std::uint32_t i = 0; i < kMaxActiveProbeVolumes; ++i)
        EXPECT_TRUE(lights.AddProbeVolume(header));
    EXPECT_FALSE(lights.AddProbeVolume(header));
    EXPECT_EQ(lights.ProbeVolumeCount, kMaxActiveProbeVolumes);

    lights.Reset();
    EXPECT_EQ(lights.ProbeVolumeCount, 0u);
}
