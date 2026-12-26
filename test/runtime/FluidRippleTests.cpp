// The waves a fluid's surface shows: what starts them, the steps a frame owes them, and the map they are
// drawn on.

#include <gtest/gtest.h>

#include <app/FluidRippleExtraction.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <render/FluidImpulses.h>
#include <render/FluidRippleClock.h>
#include <render/FluidRippleMap.h>
#include <render/RenderViewRecords.h>
#include <render/extract/Camera.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/WorldGravity.h>

#include <vector>

namespace
{
constexpr double kStep = FluidRippleClock::kStepSeconds;

FluidImpulse Push(float strength, double at = 0.0)
{
    return { .Centre = Vec3d::Zero(), .Radius = 0.3f, .Strength = strength, .At = at };
}

// Seconds halfway between a step and the next.
double HalfwayPast(int step)
{
    return (step + 0.5) * kStep;
}

// A clock whose waves started at step 10, from an impulse just before it.
struct Stirred
{
    std::vector<FluidImpulse> Impulses{ Push(0.5f, HalfwayPast(9)) };
    FluidRippleClock Clock;

    Stirred()
    {
        EXPECT_EQ(Clock.Advance(HalfwayPast(9), {}).Steps, 0u);
        EXPECT_TRUE(Clock.Advance(HalfwayPast(10), Impulses).FromStill);
    }
};

CameraRenderData EyeAt(const Vec3d& position, const Quatf& rotation)
{
    CameraRenderData eye;
    eye.Position = position;
    eye.View = Transform3f{ position, rotation, Vec3d::One() }.ToMat4().AffineInverse();
    return eye;
}
} // namespace

TEST(FluidImpulses, OnlyTheLatestAreKept)
{
    FluidImpulses impulses;
    impulses.Add(Push(0.5f, 1.0));
    impulses.Add(Push(0.5f, 1.2));
    EXPECT_EQ(impulses.All().size(), 2u);
    impulses.Add(Push(0.5f, 1.1 + FluidImpulses::kKeptSeconds));
    ASSERT_EQ(impulses.All().size(), 2u);
    EXPECT_EQ(impulses.All()[0].At, 1.2);
}

TEST(FluidImpulses, PastItsCapacityTheWeakestGoes)
{
    FluidImpulses impulses;
    for (std::size_t index = 0; index < FluidImpulses::kCapacity; ++index)
        impulses.Add(Push(index == 7 ? 0.1f : 0.5f));
    impulses.Add(Push(0.05f));
    EXPECT_EQ(impulses.All()[7].Strength, 0.1f) << "one weaker than all of them is not kept";
    impulses.Add(Push(0.9f));
    EXPECT_EQ(impulses.All().size(), FluidImpulses::kCapacity);
    EXPECT_EQ(impulses.All()[7].Strength, 0.9f);
}

TEST(FluidImpulses, AHarderPushMakesADeeperWiderDip)
{
    const FluidDip soft = DipOf(Push(0.2f));
    const FluidDip hard = DipOf(Push(0.9f));
    EXPECT_GT(hard.Depth, soft.Depth);
    EXPECT_GT(hard.Radius, soft.Radius);
}

TEST(FluidRippleClock, StillWaterOwesNothingUntilItIsStirred)
{
    FluidRippleClock clock;
    for (int frame = 0; frame < 100; ++frame)
        EXPECT_EQ(clock.Advance(HalfwayPast(frame), {}).Shown, 0.0f);
    const std::vector<FluidImpulse> impulses{ Push(0.5f, HalfwayPast(99)) };
    const FluidRippleClock::Owed owed = clock.Advance(HalfwayPast(100), impulses);
    EXPECT_EQ(owed.Steps, 1u);
    EXPECT_TRUE(owed.FromStill);
    EXPECT_EQ(owed.Shown, 1.0f);
    EXPECT_TRUE(FallsWithin(impulses[0], owed.Before, owed.Last));
}

TEST(FluidRippleClock, TheWavesRunAsFastAtAnyFrameRate)
{
    const auto stepsIn = [](int framesPerStep, int steps) {
        Stirred waves;
        std::uint32_t ran = 0;
        for (int frame = 1; frame <= steps * framesPerStep; ++frame)
            ran += waves.Clock.Advance(HalfwayPast(10) + frame * kStep / framesPerStep, waves.Impulses).Steps;
        return ran;
    };
    EXPECT_EQ(stepsIn(1, 60), 60u);
    EXPECT_EQ(stepsIn(4, 60), 60u);
}

TEST(FluidRippleClock, AFrameBetweenStepsShowsTheLastOnePartway)
{
    Stirred waves;
    const FluidRippleClock::Owed owed = waves.Clock.Advance(10.75 * kStep, waves.Impulses);
    EXPECT_EQ(owed.Steps, 0u);
    EXPECT_NEAR(owed.Into, 0.75f, 1e-4f);
}

TEST(FluidRippleClock, ASlowFrameRunsNoMoreThanItsMostAndLosesNoImpulse)
{
    Stirred waves;
    waves.Impulses.push_back(Push(0.5f, HalfwayPast(12)));
    const FluidRippleClock::Owed owed = waves.Clock.Advance(HalfwayPast(30), waves.Impulses);
    EXPECT_EQ(owed.Steps, FluidRippleClock::kMostSteps);
    EXPECT_FALSE(owed.FromStill);
    EXPECT_TRUE(FallsWithin(waves.Impulses[1], owed.Before, owed.Last));
    EXPECT_FALSE(FallsWithin(waves.Impulses[0], owed.Before, owed.Last)) << "each is taken up once";
}

TEST(FluidRippleClock, WavesFadeAfterTheLastImpulseAndAreThenStill)
{
    const auto shownAfter = [](double seconds) {
        Stirred waves;
        FluidRippleClock::Owed owed;
        for (double later = 0.0; later <= seconds; later += kStep)
            owed = waves.Clock.Advance(HalfwayPast(10) + later, waves.Impulses);
        return owed.Shown;
    };
    EXPECT_EQ(shownAfter(FluidRippleClock::kFadesAfter - 0.5), 1.0f);
    const float fading = shownAfter(FluidRippleClock::kFadesAfter + 0.5);
    EXPECT_GT(fading, 0.0f);
    EXPECT_LT(fading, 1.0f);
    EXPECT_EQ(shownAfter(FluidRippleClock::kStillAfter + 0.1), 0.0f);
}

TEST(FluidRippleClock, WavesDoNotGoOnAcrossABreakInTime)
{
    Stirred later;
    EXPECT_EQ(later.Clock.Advance(HalfwayPast(400), later.Impulses).Shown, 0.0f);
    Stirred earlier;
    EXPECT_EQ(earlier.Clock.Advance(HalfwayPast(5), earlier.Impulses).Shown, 0.0f);
}

TEST(FluidRippleClock, WaterFirstLookedAtShowsWhatHasJustStirredIt)
{
    Stirred away;
    away.Impulses.push_back(Push(0.5f, HalfwayPast(390)));
    const FluidRippleClock::Owed owed = away.Clock.Advance(HalfwayPast(400), away.Impulses);
    EXPECT_EQ(owed.Shown, 1.0f);
    EXPECT_TRUE(owed.FromStill);
    EXPECT_TRUE(FallsWithin(away.Impulses[1], owed.Before, owed.Last));
}

TEST(FluidRippleMap, ItPutsAWorldPointOnTheTexelItsWavesAreDrawnAt)
{
    FluidRippleMap map;
    map.Place = FluidRipplePlaceAround(EyeAt(Vec3d(30.0f, 1.0f, -12.0f), Quatf::Identity()), Gravity{});
    map.ShowAt(map.Place);
    const Vec3d point(33.0f, 2.0f, -17.0f);
    const Vec4 at(point.X, point.Y, point.Z, 1.0f);
    const Vec2d shown = Vec2d(map.U.Dot(at), map.V.Dot(at)) * static_cast<float>(FluidRippleMap::kTexels);
    EXPECT_NEAR(shown.X, map.Place.TexelOf(point).X, 1e-2f);
    EXPECT_NEAR(shown.Y, map.Place.TexelOf(point).Y, 1e-2f);
}

TEST(FluidRippleMap, ItsMiddleLiesAheadOfTheEyeAndUnderOneThatLooksDown)
{
    const float half = 0.5f * static_cast<float>(FluidRippleMap::kTexels);
    const Vec3d position(7.0f, 10.0f, 4.0f);
    const auto placeLooking = [&](const Quatf& rotation) {
        return FluidRipplePlaceAround(EyeAt(position, rotation), Gravity{});
    };
    const Vec2d ahead = placeLooking(Quatf::Identity())
                            .TexelOf(position + Vec3d::Forward() * FluidRippleMap::kAheadMetres);
    EXPECT_NEAR(ahead.X, half, 1.01f);
    EXPECT_NEAR(ahead.Y, half, 1.01f);

    const Vec2d under = placeLooking(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f))).TexelOf(position);
    EXPECT_NEAR(under.X, half, 1.01f);
    EXPECT_NEAR(under.Y, half, 1.01f);
}

namespace
{
// A stirred world seen from two metres over its origin, whose view holds everything near it.
struct RippledScene
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    World Entities;
    RenderViewRecords Views;
    StaticMeshHandle Slab;

    RippledScene()
    {
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<FluidVolume>();
        Entities.RegisterComponent<FluidSolidTile>();
        Entities.AddResource<FluidImpulses>().Add(Push(0.5f));
        Views.Main().Camera = EyeAt(Vec3d(0.0f, 2.0f, 0.0f), Quatf::Identity());
        Views.Main().Camera.ViewProjection = Mat4::MakeTRS(Vec3d::Zero(), Vec3d::Zero(), Vec3d(0.01f, 0.01f, 0.01f));
        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d(-1.0f, -0.1f, -1.0f), Vec3d(1.0f, 0.1f, 1.0f));
        Slab = Meshes.Adopt("slab", mesh);
    }

    template <typename Kind>
    void Add()
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent(entity, WorldTransform{});
        StaticMeshComponent drawn;
        drawn.Mesh = Slab;
        Entities.AddComponent(entity, drawn);
        Entities.AddComponent(entity, Kind{});
    }

    FluidRippleMap Extracted()
    {
        StoragePartitionSet all;
        all.Add(StoragePartitionId::Default());
        FluidRippleMap map;
        FluidRippleExtraction{}.Extract(Entities, all, Meshes, Views, map);
        return map;
    }
};
} // namespace

TEST(FluidRippleExtraction, WhatIsSolidOfASurfaceComesAfterItAndStopsItsWaves)
{
    RippledScene scene;
    scene.Add<FluidSolidTile>();
    scene.Add<FluidVolume>();
    const FluidRippleMap map = scene.Extracted();
    ASSERT_EQ(map.Surfaces.size(), 2u);
    EXPECT_FALSE(map.Surfaces[0].IsSolid);
    EXPECT_TRUE(map.Surfaces[1].IsSolid);
    EXPECT_TRUE(map.IsSeen);
}

TEST(FluidRippleExtraction, WavesAreNotSeenWhereOnlyWhatIsSolidIs)
{
    RippledScene scene;
    scene.Add<FluidSolidTile>();
    EXPECT_FALSE(scene.Extracted().IsSeen);
}
