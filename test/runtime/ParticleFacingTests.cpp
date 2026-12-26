// Facing selected by data: the quad each record makes the shader build, the
// stretch's clamp, the still particle's square, and culling that never hides a
// quad in view (docs/renderer/particles.md, "Facing" and "Extraction").

#include "ParticleTestContent.h"

#include <core/hash/SplitMix64.h>
#include <math/HalfFloat.h>
#include <math/OctahedralVector.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <numbers>

namespace
{
constexpr std::uint32_t kEverything = std::numeric_limits<std::uint32_t>::max();

ParticleQuadShape ShapeOf(const ParticleRenderInstance& instance)
{
    return static_cast<ParticleQuadShape>(instance.Appearance >> 28 & 3u);
}

float AddedHalfLength(const ParticleRenderInstance& instance)
{
    return HalfToFloat(static_cast<std::uint16_t>(instance.EmissiveShape >> 16));
}

Vec3d PositionOf(const ParticleRenderInstance& instance)
{
    return Vec3d(instance.Position[0], instance.Position[1], instance.Position[2]);
}

// The corners particle_billboard.vert.glsl builds from one record, step for
// step; a change to the shader's quads changes this with it.
std::array<Vec3d, 4> QuadCorners(const ParticleRenderInstance& instance, const ParticleRenderFrame& frame,
                                 const Vec3d& cameraPosition)
{
    const Vec3d centre = PositionOf(instance);
    const float half = instance.HalfSize;
    const std::uint32_t high = instance.EmissiveShape >> 16;
    const auto turned = [&](float x, float y) {
        const float angle = static_cast<float>(high) * (2.0f * std::numbers::pi_v<float> / 65536.0f);
        return std::array<float, 2>{ std::cos(angle) * x - std::sin(angle) * y, std::sin(angle) * x + std::cos(angle) * y };
    };
    std::array<Vec3d, 4> corners;
    for (int vertex = 0; vertex < 4; ++vertex)
    {
        const float x = static_cast<float>(vertex & 1) * 2.0f - 1.0f;
        const float y = static_cast<float>((vertex >> 1) & 1) * 2.0f - 1.0f;
        Vec3d offset;
        switch (ShapeOf(instance))
        {
        case ParticleQuadShape::Axial:
        {
            const Vec3d toCamera = (cameraPosition - centre).Normalized();
            const Vec3d axis = UnpackOctahedral(instance.AxisSoft);
            const Vec3d across = axis - toCamera * axis.Dot(toCamera);
            const float seen = across.Magnitude();
            const Vec3d along = seen > 1.0e-4f ? across * (1.0f / seen) : frame.CameraUp;
            const Vec3d side = along.Cross(toCamera).Normalized();
            offset = side * (x * half) + along * (y * (half + AddedHalfLength(instance) * seen));
            break;
        }
        case ParticleQuadShape::Across:
        {
            const Vec3d n = UnpackOctahedral(instance.AxisSoft);
            const float sign = n.Z >= 0.0f ? 1.0f : -1.0f;
            const float a = -1.0f / (sign + n.Z);
            const float b = n.X * n.Y * a;
            const Vec3d tangent(1.0f + sign * n.X * n.X * a, sign * b, -sign * n.X);
            const Vec3d bitangent(b, sign + n.Y * n.Y * a, -n.Y);
            const auto t = turned(x, y);
            offset = (tangent * t[0] + bitangent * t[1]) * half;
            break;
        }
        case ParticleQuadShape::Facing:
        {
            const auto t = turned(x, y);
            offset = (frame.CameraRight * t[0] + frame.CameraUp * t[1]) * half;
            break;
        }
        case ParticleQuadShape::Ribbon:
            ADD_FAILURE() << "a ribbon joint draws a segment to the next record, not a quad";
            break;
        }
        corners[vertex] = centre + offset;
    }
    return corners;
}

// A particle a second along +X at the point, never moving otherwise.
std::string Moving(std::string_view facing, float speed, float size, std::string_view extra = {})
{
    return std::format(R"({{ "max_particles": 4, "bursts": [ {{ "count": 1 }} ], "lifetime": [100, 100],
        "shape": "cone", "angle": 0, "speed": [{0}, {0}], "size": [{1}, {1}], "facing": "{2}"{3} }})",
                       speed, size, facing, extra);
}

const ParticleRenderInstance* WithHalfSize(const ParticleRenderFrame& frame, float half)
{
    for (const ParticleRenderInstance& instance : frame.Instances)
        if (std::abs(instance.HalfSize - half) < 1e-5f)
            return &instance;
    return nullptr;
}
} // namespace

TEST(ParticleFacing, EachFacingBuildsItsQuadFromTheRecord)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/facings.sdata", std::format(R"({{ "emitters": [ {}, {}, {}, {} ] }})",
        Moving("camera", 4.0f, 0.2f, R"(, "rotation": [90, 90])"),
        Moving("velocity", 4.0f, 0.4f, R"(, "stretch": 0.1, "max_stretch": 0.3)"),
        Moving("upright", 4.0f, 0.6f), Moving("flat", 4.0f, 0.8f, R"(, "rotation": [90, 90])")));
    (void)content.Emit(effect, Vec3d(0.0f, 0.0f, -10.0f), 1, Vec3d(1.0f, 0.0f, 0.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const Vec3d eye = Vec3d::Zero();
    extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(eye, Vec3d(0.0f, 0.0f, -1.0f)),
                      nullptr, kEverything, frame);
    ASSERT_EQ(frame.Instances.size(), 4u);

    const ParticleRenderInstance* camera = WithHalfSize(frame, 0.1f);
    ASSERT_NE(camera, nullptr);
    EXPECT_EQ(ShapeOf(*camera), ParticleQuadShape::Facing);
    EXPECT_NEAR(static_cast<int>(camera->EmissiveShape >> 16), 16384, 1) << "a quarter turn";

    const ParticleRenderInstance* velocity = WithHalfSize(frame, 0.2f);
    ASSERT_NE(velocity, nullptr);
    EXPECT_EQ(ShapeOf(*velocity), ParticleQuadShape::Axial);
    EXPECT_GT(UnpackOctahedral(velocity->AxisSoft).Dot(Vec3d(1.0f, 0.0f, 0.0f)), 0.99999f) << "along its velocity";
    EXPECT_NEAR(AddedHalfLength(*velocity), 0.15f, 1e-3f) << "4 m/s for 0.1 s is 0.4 m, held to its longest 0.3";
    float lowest = 1e9f;
    float highest = -1e9f;
    for (const Vec3d& corner : QuadCorners(*velocity, frame, eye))
    {
        lowest = std::min(lowest, corner.X);
        highest = std::max(highest, corner.X);
    }
    EXPECT_NEAR(highest - lowest, 2.0f * (0.2f + 0.15f), 1e-3f) << "seen side on, long along +X by the stretch";

    const ParticleRenderInstance* upright = WithHalfSize(frame, 0.3f);
    ASSERT_NE(upright, nullptr);
    EXPECT_EQ(ShapeOf(*upright), ParticleQuadShape::Axial);
    EXPECT_GT(UnpackOctahedral(upright->AxisSoft).Dot(Vec3d::Up()), 0.99999f);
    EXPECT_EQ(upright->EmissiveShape >> 16, 0u) << "no stretch";
    for (const Vec3d& corner : QuadCorners(*upright, frame, eye))
        EXPECT_NEAR(std::abs(corner.Y - upright->Position[1]), 0.3f, 1e-4f) << "standing straight up";

    const ParticleRenderInstance* flat = WithHalfSize(frame, 0.4f);
    ASSERT_NE(flat, nullptr);
    EXPECT_EQ(ShapeOf(*flat), ParticleQuadShape::Across);
    EXPECT_GT(UnpackOctahedral(flat->AxisSoft).Dot(Vec3d::Up()), 0.99999f);
    EXPECT_NEAR(static_cast<int>(flat->EmissiveShape >> 16), 16384, 1) << "turned about the up axis it lies across";
    for (const Vec3d& corner : QuadCorners(*flat, frame, eye))
        EXPECT_NEAR(corner.Y, flat->Position[1], 1e-5f) << "lying flat";
}

TEST(ParticleFacing, OnTheNormalAFlatQuadLiesOnTheSurfaceStruckAndAnUprightOneStandsOutOfIt)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/on_surface.sdata", std::format(R"({{ "emitters": [ {}, {} ] }})",
        Moving("flat", 0.0f, 0.2f, R"(, "facing_axis": "normal")"), Moving("upright", 0.0f, 0.4f, R"(, "facing_axis": "normal")")));
    const Vec3d slope = Vec3d(1.0f, 0.5f, 0.25f).Normalized();
    (void)content.Emit(effect, Vec3d(0.0f, 0.0f, -10.0f), 1, slope);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const Vec3d eye = Vec3d::Zero();
    extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(eye, Vec3d(0.0f, 0.0f, -1.0f)), nullptr,
                      kEverything, frame);
    const ParticleRenderInstance* flat = WithHalfSize(frame, 0.1f);
    const ParticleRenderInstance* upright = WithHalfSize(frame, 0.2f);
    ASSERT_NE(flat, nullptr);
    ASSERT_NE(upright, nullptr);
    EXPECT_EQ(ShapeOf(*flat), ParticleQuadShape::Across);
    EXPECT_EQ(ShapeOf(*upright), ParticleQuadShape::Axial);
    EXPECT_GT(UnpackOctahedral(upright->AxisSoft).Dot(slope), 0.99999f);
    for (const Vec3d& corner : QuadCorners(*flat, frame, eye))
        EXPECT_NEAR((corner - Vec3d(0.0f, 0.0f, -10.0f)).Dot(slope), 0.0f, 1e-3f) << "in the plane of the surface";
}

TEST(ParticleFacing, AStretchGrowsWithSpeedUpToItsLongest)
{
    struct Case
    {
        float Speed;
        float Added;
    };
    for (const Case test : { Case{ 1.0f, 0.05f }, Case{ 2.0f, 0.1f }, Case{ 10.0f, 0.25f } })
    {
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://fx/streak.sdata",
                                       std::format(R"({{ "emitters": [ {} ] }})",
                                                   Moving("velocity", test.Speed, 0.1f,
                                                          R"(, "stretch": 0.1, "max_stretch": 0.5)"))),
                           Vec3d(0.0f, 0.0f, -10.0f), 1, Vec3d(0.0f, 1.0f, 0.0f));
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f)),
                          nullptr, kEverything, frame);
        ASSERT_EQ(frame.Instances.size(), 1u);
        EXPECT_NEAR(AddedHalfLength(frame.Instances[0]), test.Added, 1e-3f) << test.Speed << " m/s";
    }
}

TEST(ParticleFacing, AStillVelocityFacingParticleDrawsAsAnUnturnedCameraFacingSquare)
{
    ParticleTestContent content;
    (void)content.Emit(content.Add("asset://fx/still.sdata", std::format(R"({{ "emitters": [ {} ] }})",
                                                                         Moving("velocity", 0.0f, 0.5f))),
                       Vec3d(0.0f, 0.0f, -10.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f)),
                      nullptr, kEverything, frame);
    ASSERT_EQ(frame.Instances.size(), 1u);
    EXPECT_EQ(ShapeOf(frame.Instances[0]), ParticleQuadShape::Facing) << "no velocity, so no direction to face";
    EXPECT_EQ(frame.Instances[0].EmissiveShape >> 16, 0u) << "unturned";
    EXPECT_FLOAT_EQ(frame.Instances[0].HalfSize, 0.25f) << "the size it was given";
}

TEST(ParticleFacing, ALocalSpaceParticleStretchesAlongItsVelocityTurnedIntoTheWorld)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add(
        "asset://fx/local.sdata",
        R"({ "emitters": [ { "max_particles": 4, "bursts": [ { "count": 1 } ], "lifetime": [100, 100], "shape": "cone",
             "angle": 0, "speed": [3, 3], "size": [0.1, 0.1], "facing": "velocity" } ] })");
    // A quarter turn about +Z lays the frame's up, the cone's axis, along -X.
    const Quatf quarter = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float> / 2.0f);
    const ParticleEffectHandle held =
        content.Hold(effect, Vec3d(0.0f, 0.0f, -10.0f), 1, ParticleSimulationSpace::Local);
    content.Follow(held, Vec3d(0.0f, 0.0f, -10.0f), 0.0, 0, quarter);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f)),
                      nullptr, kEverything, frame);
    ASSERT_EQ(frame.Instances.size(), 1u);
    EXPECT_GT(UnpackOctahedral(frame.Instances[0].AxisSoft).Dot(quarter.RotateVector(Vec3d::Up())), 0.9999f);
}

TEST(ParticleFacing, EveryCornerOfEveryQuadLiesWithinItsEmittersReach)
{
    const char* const facings[] = { "camera", "velocity", "upright", "flat" };
    for (const char* facing : facings)
    {
        const bool turns = std::string_view(facing) == "camera" || std::string_view(facing) == "flat";
        const bool stretches = std::string_view(facing) == "velocity";
        const std::string json = std::format(R"({{ "emitters": [ {{ "max_particles": 512, "bursts": [ {{ "count": 400 }} ],
            "lifetime": [2, 4], "shape": "sphere", "radius": 2, "speed": [0, 30], "size": [0.1, 0.6],
            "size_over_life": [ {{ "at": 0, "value": 0.5 }}, {{ "at": 0.5, "value": 2 }}, {{ "at": 1, "value": 1 }} ],
            "gravity": 1, "facing": "{}"{}{} }} ] }})",
                                             facing, turns ? R"(, "rotation": [0, 360], "spin": [-200, 200])" : "",
                                             stretches ? R"(, "stretch": 0.2, "max_stretch": 1.5)" : "");
        const float reach = ParticleTestContent::Compile(json)->Emitters[0].MaxReach;
        ParticleTestContent content;
        (void)content.Emit(content.Add("asset://fx/reach.sdata", json), Vec3d(0.0f, 0.0f, -20.0f));
        content.Advance(0.37);
        std::uint64_t random = 7;
        for (int view = 0; view < 8; ++view)
        {
            const auto unit = [&] { return static_cast<float>(SplitMix64(random) >> 40) / 16777216.0f; };
            const Vec3d eye(unit() * 40.0f - 20.0f, unit() * 40.0f - 20.0f, unit() * 20.0f);
            ParticleExtractor extractor;
            ParticleRenderFrame frame;
            extractor.Extract(content.Runtime, ParticleTestContent::CameraLooking(eye, Vec3d(0.0f, 0.0f, -20.0f)),
                              nullptr, kEverything, frame);
            ASSERT_FALSE(frame.Instances.empty());
            for (const ParticleRenderInstance& instance : frame.Instances)
                for (const Vec3d& corner : QuadCorners(instance, frame, eye))
                    ASSERT_LE((corner - PositionOf(instance)).Magnitude(), reach * 1.0001f + 1e-5f)
                        << facing << ": a corner past the reach culling grows bounds by";
        }
    }
}

// Every quad whose corners' box touches the view is drawn, under cameras around
// every facing in world and local space and a 100 m trail whose emitter moved on.
TEST(ParticleFacing, CullingNeverHidesAQuadInView)
{
    ParticleTestContent content;
    const char* const facings[] = { "camera", "velocity", "upright", "flat" };
    std::uint64_t seed = 1;
    std::vector<ParticleEffectHandle> locals;
    for (const char* facing : facings)
    {
        const bool turns = std::string_view(facing) == "camera" || std::string_view(facing) == "flat";
        const std::string extra = std::format(R"("facing": "{}"{}{})", facing,
                                              turns ? R"(, "rotation": [0, 360])" : "",
                                              std::string_view(facing) == "velocity" ? R"(, "max_stretch": 3, "stretch": 0.3)" : "");
        const DataAssetHandle burst = content.Add(std::format("asset://fx/burst_{}.sdata", facing), std::format(
            R"({{ "emitters": [ {{ "max_particles": 64, "bursts": [ {{ "count": 40 }} ], "lifetime": [5, 5],
                "shape": "sphere", "radius": 1, "speed": [1, 8], "drag": 0.3, "gravity": 0.5, "turbulence": 0.3,
                "size": [0.2, 0.9], {} }} ] }})", extra));
        for (int n = 0; n < 6; ++n)
            (void)content.Emit(burst, Vec3d(static_cast<float>(n % 3) * 15.0f - 15.0f, static_cast<float>(n / 3) * 8.0f - 4.0f,
                                            -30.0f + static_cast<float>(n) * 9.0f),
                               ++seed);
        locals.push_back(content.Hold(burst, Vec3d(6.0f, 2.0f, -12.0f), ++seed, ParticleSimulationSpace::Local));
        const DataAssetHandle trail = content.Add(std::format("asset://fx/trail_{}.sdata", facing), std::format(
            R"({{ "emitters": [ {{ "max_particles": 4096, "per_metre": 6, "lifetime": [3, 3], "speed": [0, 1],
                "size": [0.3, 0.5], {} }} ] }})", extra));
        const ParticleEffectHandle bolt = content.Hold(trail, Vec3d(-50.0f, 1.0f, -20.0f), ++seed);
        for (int frame = 1; frame <= 20; ++frame)
            content.Follow(bolt, Vec3d(-50.0f + 5.0f * static_cast<float>(frame), 1.0f, -20.0f), 0.05);
        content.Runtime.End(bolt, ParticleEndPolicy::Expire);
    }
    // Local-space particles draw only while their anchor is placed, turned here.
    content.Runtime.Admit(content.Effects);
    for (const ParticleEffectHandle local : locals)
        content.Runtime.Place(local,
                              ParticleTestContent::FrameAt(Vec3d(6.0f, 2.0f, -12.0f),
                                                           Quatf::FromAxisAngle(Vec3d(1.0f, 1.0f, 0.0f).Normalized(), 0.8f)),
                              0);
    content.Runtime.Advance(content.Effects, 0.3);

    Frustum everything;
    for (Plane& plane : everything.Planes)
        plane = Plane(Vec3d::Zero(), 1.0f);
    const auto bytesOf = [](const std::vector<ParticleRenderInstance>& instances) {
        std::vector<std::array<std::uint8_t, sizeof(ParticleRenderInstance)>> bytes(instances.size());
        for (std::size_t n = 0; n < instances.size(); ++n)
            std::memcpy(bytes[n].data(), &instances[n], sizeof(ParticleRenderInstance));
        std::ranges::sort(bytes);
        return bytes;
    };

    std::uint64_t random = 99;
    std::uint32_t culled = 0;
    std::uint32_t inView = 0;
    for (int view = 0; view < 120; ++view)
    {
        const auto unit = [&] { return static_cast<float>(SplitMix64(random) >> 40) / 16777216.0f; };
        const Vec3d eye(unit() * 120.0f - 60.0f, unit() * 30.0f - 10.0f, unit() * 60.0f - 30.0f);
        const Vec3d at(unit() * 120.0f - 60.0f, unit() * 20.0f - 10.0f, unit() * 60.0f - 40.0f);
        if ((at - eye).Magnitude() < 1.0f)
            continue;
        const CameraRenderData camera = ParticleTestContent::CameraLooking(eye, at, 16.0f / 9.0f);
        CameraRenderData unculled = camera;
        unculled.ViewFrustum = everything;
        ParticleExtractor extractor;
        ParticleRenderFrame drawn;
        ParticleRenderFrame all;
        extractor.Extract(content.Runtime, camera, nullptr, kEverything, drawn);
        extractor.Extract(content.Runtime, unculled, nullptr, kEverything, all);
        culled += drawn.EmittersCulled;
        std::vector<ParticleRenderInstance> seen;
        for (const ParticleRenderInstance& instance : all.Instances)
        {
            Aabb3d box = Aabb3d::Empty();
            for (const Vec3d& corner : QuadCorners(instance, all, eye))
                box.ExpandToInclude(corner);
            if (camera.ViewFrustum.IntersectsAabb(box))
                seen.push_back(instance);
        }
        inView += static_cast<std::uint32_t>(seen.size());
        const auto drawnBytes = bytesOf(drawn.Instances);
        const auto seenBytes = bytesOf(seen);
        ASSERT_TRUE(std::ranges::includes(drawnBytes, seenBytes))
            << "view " << view << ": a quad in view was culled with its emitter";
    }
    EXPECT_GT(culled, 100u) << "the views cull, so the check means something";
    EXPECT_GT(inView, 1000u);
}

TEST(ParticleFacing, TheFacingDemonstrationsDrawTheirQuads)
{
    const CameraRenderData camera = ParticleTestContent::CameraLooking(Vec3d(0.0f, 3.0f, 6.0f), Vec3d::Zero());
    {
        ParticleTestContent content;
        (void)content.Emit(content.AddFixture("spark_shower"), Vec3d::Zero());
        content.Advance(1.0 / 60.0);
        content.Advance(1.0 / 60.0);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        extractor.Extract(content.Runtime, camera, nullptr, kEverything, frame);
        ASSERT_FALSE(frame.Instances.empty());
        for (const ParticleRenderInstance& spark : frame.Instances)
        {
            EXPECT_EQ(ShapeOf(spark), ParticleQuadShape::Axial) << "every spark streaks along its flight";
            EXPECT_GT(AddedHalfLength(spark), 0.05f);
            EXPECT_LE(AddedHalfLength(spark), 0.25f + 1e-3f) << "within half its longest stretch";
        }
    }
    {
        ParticleTestContent content;
        (void)content.Emit(content.AddFixture("splash_ring"), Vec3d::Zero());
        content.Advance(1.0 / 60.0);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        extractor.Extract(content.Runtime, camera, nullptr, kEverything, frame);
        std::uint32_t rings = 0;
        std::uint32_t columns = 0;
        std::uint32_t droplets = 0;
        for (const ParticleRenderInstance& particle : frame.Instances)
        {
            const bool up = UnpackOctahedral(particle.AxisSoft).Dot(Vec3d::Up()) > 0.9999f;
            if (ShapeOf(particle) == ParticleQuadShape::Across && up)
                ++rings;
            else if (ShapeOf(particle) == ParticleQuadShape::Axial && up && particle.EmissiveShape >> 16 == 0)
                ++columns;
            else if (ShapeOf(particle) == ParticleQuadShape::Axial)
                ++droplets;
        }
        EXPECT_EQ(rings, 2u) << "the rings lie flat on the ground";
        EXPECT_EQ(columns, 1u) << "the column stands up";
        EXPECT_EQ(droplets, 12u) << "the droplets streak";
    }
}
