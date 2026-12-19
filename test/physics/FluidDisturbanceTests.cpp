// How hard a thing going through a fluid's surface, or moving about in it, disturbs it.

#include <physics/FluidDisturbance.h>

#include <gtest/gtest.h>

namespace
{
constexpr float kTick = 1.0f / 60.0f;
const Plane kSurface = Plane::FromNormalAndPoint(Vec3d::Up(), Vec3d::Zero());

// A half-metre cube of `mass`, going from height `from` to height `to` in a tick.
FluidMover Crate(float from, float to, float mass = 20.0f)
{
    return { .From = Vec3d(0.0f, from, 0.0f), .To = Vec3d(0.0f, to, 0.0f), .HalfHeight = 0.25f, .Radius = 0.25f, .Mass = mass };
}

float StrengthOf(const FluidMover& mover)
{
    const std::optional<FluidDisturbance> made = DisturbanceOf(kSurface, mover, kTick);
    return made ? made->Strength : 0.0f;
}
} // namespace

TEST(FluidDisturbance, NothingIsDisturbedByWhatIsNotInTheSurface)
{
    EXPECT_FALSE(DisturbanceOf(kSurface, Crate(1.0f, 0.5f), kTick).has_value());
    EXPECT_FALSE(DisturbanceOf(kSurface, Crate(-1.0f, -1.2f), kTick).has_value());
    EXPECT_EQ(StrengthOf(Crate(0.1f, 0.1f)), 0.0f) << "what rests in it leaves it still";
}

TEST(FluidDisturbance, HeavierAndFasterIsHarderAndNeverPastOne)
{
    const float light = StrengthOf(Crate(0.3f, 0.2f, 5.0f));
    const float heavy = StrengthOf(Crate(0.3f, 0.2f, 80.0f));
    const float fast = StrengthOf(Crate(0.4f, 0.1f, 80.0f));
    EXPECT_GT(light, 0.0f);
    EXPECT_GT(heavy, light);
    EXPECT_GT(fast, heavy);
    EXPECT_LT(StrengthOf(Crate(30.0f, -30.0f, 1.0e6f)), 1.0f);
}

TEST(FluidDisturbance, EitherEndGoingThroughIsACrossingAndMovingBetweenIsNot)
{
    const auto crosses = [](float from, float to) { return DisturbanceOf(kSurface, Crate(from, to), kTick)->Crossed; };
    EXPECT_TRUE(crosses(0.3f, 0.2f)) << "its bottom goes in";
    EXPECT_TRUE(crosses(-0.2f, -0.3f)) << "its top goes under";
    EXPECT_TRUE(crosses(-0.3f, -0.2f)) << "its top comes up";
    EXPECT_FALSE(crosses(0.1f, 0.05f));
}

TEST(FluidDisturbance, AFastThingIsFoundWhereItWentThrough)
{
    FluidMover bolt{ .From = Vec3d(0.0f, 1.0f, 0.0f), .To = Vec3d(4.0f, -3.0f, 0.0f), .HalfHeight = 0.05f,
                     .Radius = 0.05f, .Mass = FluidMassDisplaced(0.05f) };
    const std::optional<FluidDisturbance> made = DisturbanceOf(kSurface, bolt, kTick);
    ASSERT_TRUE(made.has_value());
    EXPECT_TRUE(made->Crossed);
    EXPECT_NEAR(made->Point.X, 1.0f, 1e-4f);
    EXPECT_NEAR(made->Point.Y, 0.0f, 1e-4f);
}

TEST(FluidDisturbance, WhatStirsDisturbsItWithoutMoving)
{
    FluidMover swimmer = Crate(0.0f, 0.0f, 75.0f);
    swimmer.Stir = 0.25f;
    const float still = StrengthOf(swimmer);
    EXPECT_GT(still, 0.0f);
    swimmer.To.X = 3.0f * kTick;
    EXPECT_GT(StrengthOf(swimmer), still);
}

TEST(FluidDisturbance, GoingInAtASlantIsAsHardAsGoingStraightIn)
{
    constexpr float kMetresATick = 8.0f * kTick;
    FluidMover straight{ .To = Vec3d(0.0f, -kMetresATick, 0.0f), .HalfHeight = 0.05f, .Radius = 0.05f,
                         .Mass = FluidMassDisplaced(0.05f) };
    FluidMover slanting = straight;
    slanting.To = Vec3d(0.8f * kMetresATick, -0.6f * kMetresATick, 0.0f);
    EXPECT_NEAR(StrengthOf(slanting), StrengthOf(straight), 1e-5f);
}
