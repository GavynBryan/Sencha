// The rings a fluid's surface shows: how one spreads and dies, how many are kept, and the map they are
// drawn on.

#include <gtest/gtest.h>

#include <math/Angle.h>
#include <render/FluidRippleMap.h>
#include <render/FluidRipples.h>
#include <render/extract/Camera.h>
#include <world/WorldGravity.h>

#include <cmath>
#include <vector>

namespace
{
constexpr float kGravity = WorldGravity{}.Strength;

FluidRipple Ring(float strength, const Vec3d& centre = Vec3d::Zero(), double startedAt = 0.0)
{
    return { .Centre = centre, .Radius = 0.3f, .Strength = strength, .StartedAt = startedAt };
}

CameraRenderData EyeAt(const Vec3d& position, const Quatf& rotation)
{
    CameraRenderData eye;
    eye.Position = position;
    eye.View = Transform3f{ position, rotation, Vec3d::One() }.ToMat4().AffineInverse();
    return eye;
}

// Where the map has a world point, in metres from its corner.
Vec2d PlaceOn(const FluidRippleMap& map, const Vec3d& point)
{
    const Vec4 at(point.X, point.Y, point.Z, 1.0f);
    return Vec2d(map.U.Dot(at), map.V.Dot(at)) * FluidRippleMap::kMetres;
}
} // namespace

TEST(FluidRipples, ARingSpreadsAndLowersUntilItIsSpent)
{
    const FluidRipple ring = Ring(0.8f);
    FluidRippleShape last = ShapeAt(ring, 0.0, kGravity);
    for (double seconds = 0.25; StrengthLeft(ring, seconds) > 0.0f; seconds += 0.25)
    {
        const FluidRippleShape now = ShapeAt(ring, seconds, kGravity);
        EXPECT_GT(now.Front, last.Front);
        EXPECT_LT(now.Slope, last.Slope);
        last = now;
    }
    EXPECT_EQ(ShapeAt(ring, 10.0, kGravity).Slope, 0.0f);
    EXPECT_GT(StrengthLeft(ring, 1.0), StrengthLeft(Ring(0.2f), 1.0)) << "a harder one outlasts a weaker";
}

TEST(FluidRipples, OneSpreadsSlowerWhereTheWorldPullsLess)
{
    const FluidRipple ring = Ring(0.8f);
    EXPECT_LT(ShapeAt(ring, 1.0, 1.6f).Front, ShapeAt(ring, 1.0, kGravity).Front);
}

TEST(FluidRipples, PastItsCapacityTheWeakestGoes)
{
    FluidRipples ripples;
    for (std::size_t index = 0; index < FluidRipples::kCapacity; ++index)
        ripples.Add(Ring(index == 7 ? 0.1f : 0.5f), 0.0);
    ripples.Add(Ring(0.05f), 0.0);
    EXPECT_EQ(ripples.All().size(), FluidRipples::kCapacity);
    EXPECT_EQ(ripples.All()[7].Strength, 0.1f) << "one weaker than all of them is not kept";
    ripples.Add(Ring(0.9f), 0.0);
    EXPECT_EQ(ripples.All().size(), FluidRipples::kCapacity);
    EXPECT_EQ(ripples.All()[7].Strength, 0.9f);
    ripples.Add(Ring(0.5f, Vec3d::Zero(), 20.0), 20.0);
    EXPECT_EQ(ripples.All().size(), 1u) << "the spent ones made room";
}

TEST(FluidRippleMap, ItHoldsTheRingsThatReachItWhereTheyStand)
{
    const std::vector<FluidRipple> ripples{ Ring(0.5f, Vec3d(3.0f, 2.0f, -5.0f)), Ring(0.5f, Vec3d(200.0f, 0.0f, 0.0f)),
                                            Ring(0.5f, Vec3d::Zero(), -20.0) };
    FluidRippleMap map;
    map.LayOut(ripples, EyeAt(Vec3d(0.0f, 1.0f, 0.0f), Quatf::Identity()), Gravity{});
    ASSERT_EQ(map.Rings.size(), 1u) << "the one out of reach and the one spent are not drawn";
    const Vec2d place = PlaceOn(map, ripples[0].Centre);
    EXPECT_NEAR(map.Rings[0].CentreU, place.X, 1e-3f);
    EXPECT_NEAR(map.Rings[0].CentreV, place.Y, 1e-3f);
}

TEST(FluidRippleMap, ItsMiddleLiesAheadOfTheEyeAndUnderOneThatLooksDown)
{
    const float half = 0.5f * FluidRippleMap::kMetres;
    const float texel = FluidRippleMap::kMetres / static_cast<float>(FluidRippleMap::kTexels);
    const Vec3d position(7.0f, 10.0f, 4.0f);
    FluidRippleMap map;
    map.LayOut({}, EyeAt(position, Quatf::Identity()), Gravity{});
    const Vec2d ahead = PlaceOn(map, position + Vec3d::Forward() * FluidRippleMap::kAheadMetres);
    EXPECT_NEAR(ahead.X, half, texel * 1.01f);
    EXPECT_NEAR(ahead.Y, half, texel * 1.01f);

    map.LayOut({}, EyeAt(position, Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f))), Gravity{});
    const Vec2d under = PlaceOn(map, position);
    EXPECT_NEAR(under.X, half, texel * 1.01f);
    EXPECT_NEAR(under.Y, half, texel * 1.01f);
}

TEST(FluidRippleMap, ItMovesByWholeTexelsSoRingsDoNotShimmer)
{
    const float texel = FluidRippleMap::kMetres / static_cast<float>(FluidRippleMap::kTexels);
    const Vec3d point(1.0f, 0.0f, -2.0f);
    FluidRippleMap before;
    before.LayOut({}, EyeAt(Vec3d::Zero(), Quatf::Identity()), Gravity{});
    FluidRippleMap after;
    after.LayOut({}, EyeAt(Vec3d(0.33f, 0.0f, -0.71f), Quatf::Identity()), Gravity{});
    const Vec2d moved = (PlaceOn(after, point) - PlaceOn(before, point)) / texel;
    EXPECT_NEAR(moved.X, std::round(moved.X), 0.02f);
    EXPECT_NEAR(moved.Y, std::round(moved.Y), 0.02f);
    EXPECT_NE(std::round(moved.X), 0.0f);
}
