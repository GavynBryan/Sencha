#include "LightImageTestScene.h"
#include "LinkedViewTestScene.h"

#include <render/LightImageCasters.h>
#include <render/LightImageShadow.h>
#include <render/LinkedViewCamera.h>
#include <render/OpeningCut.h>
#include <render/SpotLightComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <set>
#include <vector>

// The shadow view of a light carried through a link, and what it is blocked by:
// docs/renderer/linked-lights.md, "Shadows".
using namespace LinkedViewTestScene;
using namespace LightImageTestScene;

namespace
{
struct Placed
{
    Vec3d Ndc;
    float ClipW = 0.0f;
};

Placed Project(const Mat4& viewProjection, const Vec3d& point)
{
    const Vec4 clip = viewProjection * Vec4(point.X, point.Y, point.Z, 1.0f);
    return Placed{ Vec3d(clip.X / clip.W, clip.Y / clip.W, clip.Z / clip.W), clip.W };
}

GpuLightImage ImageAt(const ApertureFrame& far, const Vec3d& light, float range = 10.0f)
{
    return *MakeGpuLightImage(MakePointGpuLight(light, PointOf(range)), far);
}

SpotShadowRequest ShadowOfTheRoomsLight()
{
    const auto carried = CarryLightThroughLink({}, MakePointGpuLight(kInFrontOfRoomEnd, PointOf()),
                                               Way(kRoomEnd, kHallEnd), LightShadowSettings{});
    return *carried->Shadow;
}

Aabb3d Box(const Vec3d& centre, const Vec3d& half)
{
    return Aabb3d(centre - half, centre + half);
}

// The casters the view of the room's light gathers from `bounds` alone.
std::vector<ShadowCasterItem> CastersFrom(const Aabb3d& bounds)
{
    ShadowCasterSet all;
    all.Items.emplace_back().WorldBounds = bounds;
    const SpotShadowRequest shadow = ShadowOfTheRoomsLight();
    const LightImageCasterFilter filter(shadow.ViewProjection, *shadow.CarriedThrough);
    ShadowCasterSet gathered;
    filter.Gather(all, gathered);
    EXPECT_EQ(filter.MayCast(bounds), !gathered.Items.empty()) << "what invalidates the view is what it draws";
    return gathered.Items;
}

const Vec3d kCrate{ 0.4f, 0.4f, 0.4f };
} // namespace

TEST(LightImageShadowView, HoldsTheOpeningAndEveryPointTheImageLights)
{
    std::mt19937 random(19);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    int lit = 0;
    for (const float fromOrigin : { 20.0f, 200.0f, 5000.0f })
    {
        for (int round = 0; round < 100; ++round)
        {
            const ApertureFrame far = MakeApertureFrame(
                Pose(Vec3d{ unit(random), unit(random), unit(random) } * fromOrigin, unit(random) * 180.0f,
                     unit(random) * 80.0f),
                Vec2d{ 1.0f, 1.5f });
            const Vec3d light = far.Origin - far.Normal * (0.6f + 3.0f * std::abs(unit(random)))
                + far.Right * unit(random) * 2.0f + far.Up * unit(random) * 2.0f;
            const auto image = WithoutSteepLight(ImageAt(far, light));
            ASSERT_TRUE(image.has_value());
            const Mat4 view = MakeLightImageShadowView(*image, {}).ViewProjection;

            for (const Vec3d& corner : CornersOf(far).Points)
            {
                const Placed at = Project(view, corner);
                EXPECT_GT(at.ClipW, 0.0f);
                EXPECT_GE(std::abs(at.Ndc.X), 0.75f) << "the opening fills the tile but for the filter's rim";
                EXPECT_GE(std::abs(at.Ndc.Y), 0.75f);
                EXPECT_LT(std::abs(at.Ndc.X), 0.97f);
                EXPECT_LT(std::abs(at.Ndc.Y), 0.97f);
            }
            for (int point = 0; point < 100; ++point)
            {
                const Vec3d surface = far.Origin + Vec3d{ unit(random), unit(random), unit(random) } * 10.0f;
                if (!LightImageReaches(*image, surface) || (surface - light).Magnitude() >= 10.0f)
                    continue;
                ++lit;
                const Placed at = Project(view, surface);
                EXPECT_LE(std::abs(at.Ndc.X), 0.98f) << fromOrigin << " " << round;
                EXPECT_LE(std::abs(at.Ndc.Y), 0.98f);
                EXPECT_GE(at.Ndc.Z, -1.0e-5f);
                EXPECT_LE(at.Ndc.Z, 1.0f);
            }
        }
    }
    EXPECT_GT(lit, 500);
}

// LightImageNormalInTexels moves the sample; past the map's edge it would read as lit.
TEST(LightImageShadowView, TheRimHoldsAllTheFilterReadsOfASurfaceAtTheEdge)
{
    std::mt19937 random(7);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    for (const auto& [softness, depth] : { std::pair{ 1.0f, 3.3f }, { 4.0f, 3.3f }, { 1.0f, 0.2f }, { 0.5f, 0.2f } })
    {
        const LightShadowSettings settings{ .FilterTexels = softness };
        const Vec3d light = kHallEnd.Origin - kHallEnd.Normal * depth;
        const GpuLightImage image = ImageAt(kHallEnd, light);
        const SpotShadowView view = MakeLightImageShadowView(image, settings);
        const float reach = SpotShadowFilterReach(softness);
        const float texelAtRange =
            view.SamplingParams.X * static_cast<float>(kSpotShadowInnerExtent) / kSmallestShadowTileInnerTexels;
        for (int point = 0; point < 2000; ++point)
        {
            const Vec3d edge = kHallEnd.Origin + kHallEnd.Right * 1.0f + kHallEnd.Up * (1.5f * unit(random));
            const Vec3d surface = light + (edge - light) * (1.05f + std::abs(unit(random)));
            const Vec3d toLight = (light - surface).Normalized();
            Vec3d normal = Vec3d{ unit(random), unit(random), unit(random) }.Normalized();
            normal = normal.Dot(toLight) < 0.0f ? -normal : normal;
            const float forward = (surface - light).Dot(kHallEnd.Normal);
            const Placed at = Project(view.ViewProjection,
                                      surface + normal * (reach * texelAtRange * forward / 10.0f));
            const float read = 2.0f * reach / kSmallestShadowTileInnerTexels;
            ASSERT_LE(std::abs(at.Ndc.X) + read, 1.0f) << "softness " << softness << ", depth " << depth;
            ASSERT_LE(std::abs(at.Ndc.Y) + read, 1.0f) << "softness " << softness << ", depth " << depth;
        }
    }
}

TEST(LightImageShadowView, DrawsTheOpeningTheWayUpTheLightSeesIt)
{
    const Mat4 view = ShadowOfTheRoomsLight().ViewProjection;
    const Placed right = Project(view, kHallEnd.Origin + kHallEnd.Right * 0.5f);
    const Placed up = Project(view, kHallEnd.Origin + kHallEnd.Up * 0.5f);
    EXPECT_GT(right.Ndc.X, 0.1f);
    EXPECT_NEAR(right.Ndc.Y, 0.0f, 1.0e-4f);
    EXPECT_LT(up.Ndc.Y, -0.1f) << "down the target is up in the world, as every other view draws";
    EXPECT_GT(Project(view, kHallEnd.Origin).Ndc.Z, Project(view, kInFrontOfHallEnd).Ndc.Z) << "nearer is greater";
}

// The limit on how wide the view opens: docs/renderer/linked-lights.md, "Limits".
TEST(LightImageShadowView, AnImageLosesOnlyTheLightTooSteepForAMap)
{
    const auto before = [](float depth, float aside = 0.0f) {
        return ImageAt(kHallEnd, kHallEnd.Origin - kHallEnd.Normal * depth + kHallEnd.Right * aside);
    };
    // The opening is 1 m half across and 1.5 m half up, so straight on its steepest light is 1.5 over the depth.
    const GpuLightImage within = before(1.5f / (kSteepestShadowedImageSlope - 0.1f));
    const auto kept = WithoutSteepLight(within);
    ASSERT_TRUE(kept.has_value());
    EXPECT_EQ(std::memcmp(&*kept, &within, sizeof within), 0) << "within the limit the image is the one it was";

    const float depth = 0.05f;
    const auto narrowed = WithoutSteepLight(before(depth));
    ASSERT_TRUE(narrowed.has_value());
    const Vec3d light = kHallEnd.Origin - kHallEnd.Normal * depth;
    const auto litAtSlope = [&](float slope) {
        return LightImageReaches(*narrowed, light + (kHallEnd.Normal + kHallEnd.Right * slope) * 0.5f);
    };
    EXPECT_TRUE(litAtSlope(0.0f));
    EXPECT_TRUE(litAtSlope(kSteepestShadowedImageSlope - 0.1f));
    EXPECT_FALSE(litAtSlope(kSteepestShadowedImageSlope + 0.1f));
    const Placed atTheLimit = Project(MakeLightImageShadowView(*narrowed, {}).ViewProjection,
                                      light + (kHallEnd.Normal + kHallEnd.Right * kSteepestShadowedImageSlope) * 0.5f);
    EXPECT_GT(atTheLimit.Ndc.X, 0.75f);
    EXPECT_LT(atTheLimit.Ndc.X, 0.97f) << "the map covers what is left";

    EXPECT_FALSE(WithoutSteepLight(before(0.1f, 3.0f)).has_value()) << "all of it is steeper than the limit";
}

TEST(LightImageShadowView, OnlyALightThatCastsLiveShadowsIsNarrowedOrAsksForAMap)
{
    const LightImageWay way = Way(kRoomEnd, kHallEnd);
    const Vec3d close = kRoomEnd.Origin + kRoomEnd.Normal * 0.05f;
    const GpuLight light = MakePointGpuLight(close, PointOf());
    const auto plain = CarryLightThroughLink({}, light, way);
    const auto shadowed = CarryLightThroughLink({}, light, way, LightShadowSettings{});
    ASSERT_TRUE(plain.has_value());
    ASSERT_TRUE(shadowed.has_value());
    EXPECT_FALSE(plain->Shadow.has_value());
    EXPECT_TRUE(shadowed->Shadow.has_value());
    EXPECT_NE(std::memcmp(&plain->Image, &shadowed->Image, sizeof(GpuLightImage)), 0);

    PointLightComponent casts = PointOf();
    casts.CastShadows = true;
    EXPECT_TRUE(LightShadowSettingsOf(casts, 1.0f).has_value());
    casts.BakeContribution = LightBakeContribution::Direct;
    EXPECT_FALSE(LightShadowSettingsOf(casts, 1.0f).has_value()) << "its shadows are in the bake";
    casts.BakeContribution = LightBakeContribution::None;
    casts.CastShadows = false;
    EXPECT_FALSE(LightShadowSettingsOf(casts, 1.0f).has_value());

    SpotLightComponent spot{};
    spot.CastShadows = true;
    spot.ShadowUpdate = ShadowUpdatePolicy::EveryFrame;
    const auto settings = LightShadowSettingsOf(spot, 1.0f);
    ASSERT_TRUE(settings.has_value());
    EXPECT_EQ(settings->TileSize, static_cast<std::uint32_t>(spot.ShadowResolution));
    EXPECT_EQ(settings->Policy, ShadowUpdatePolicy::EveryFrame);
}

TEST(LightImageShadowKey, IsItsOwnForEveryLinkSideAndKindOfLight)
{
    const RenderEntityKey light{ .Entity = EntityId{ 7, 1 } };
    std::set<RenderEntityKey> keys{ light };
    for (const std::uint64_t link : { 1ull, 2ull })
        for (const DockSide side : { DockSide::A, DockSide::B })
            for (const GpuLightType type : { GpuLightType::Point, GpuLightType::Spot })
                keys.insert(ShadowSlotKeyOf(LightImageKey{ LinkId{ link }, side, light, type }));
    EXPECT_EQ(keys.size(), 9u) << "none is another's, nor the light's own";
    EXPECT_EQ(ShadowSlotKeyOf(LightImageKey{ .Light = light }), ShadowSlotKeyOf(LightImageKey{ .Light = light }));
}

TEST(LightImageCasters, ComeFromInFrontOfBothOpenings)
{
    const auto inRoom = CastersFrom(Box(kRoomEnd.Origin + kRoomEnd.Normal * 1.5f, kCrate));
    ASSERT_EQ(inRoom.size(), 1u);
    EXPECT_FALSE(inRoom[0].ClipPlane.has_value());
    const Vec3d carried = (inRoom[0].WorldBounds.Min + inRoom[0].WorldBounds.Max) * 0.5f;
    EXPECT_NEAR((carried - (kHallEnd.Origin - kHallEnd.Normal * 1.5f)).Magnitude(), 0.0f, 1.0e-3f)
        << "as far behind the far opening as it stands before the near one";

    const Aabb3d hallCrate = Box(kHallEnd.Origin + kHallEnd.Normal * 2.0f, kCrate);
    const auto inHall = CastersFrom(hallCrate);
    ASSERT_EQ(inHall.size(), 1u);
    EXPECT_FALSE(inHall[0].ClipPlane.has_value());
    EXPECT_EQ(inHall[0].WorldBounds, hallCrate);
    EXPECT_EQ(inHall[0].WorldMatrix, Mat4::Identity());
}

TEST(LightImageCasters, NothingBehindAnOpeningOrOutOfTheLightsWayCasts)
{
    EXPECT_TRUE(CastersFrom(Box(kRoomEnd.Origin - kRoomEnd.Normal * 1.5f, kCrate)).empty());
    EXPECT_TRUE(CastersFrom(Box(kHallEnd.Origin - kHallEnd.Normal * 1.5f, kCrate)).empty())
        << "the image stands there, but the crate is behind the wall";
    EXPECT_TRUE(CastersFrom(Box(kInFrontOfRoomEnd + kRoomEnd.Normal * 1.5f, kCrate)).empty()) << "behind the light";
    EXPECT_TRUE(CastersFrom(Box(kHallEnd.Origin + kHallEnd.Normal * 1.0f + kHallEnd.Right * 4.0f, kCrate)).empty());
}

TEST(LightImageCasters, TheWallAnOpeningLiesOnNeverShadowsIt)
{
    for (const ApertureFrame& end : { kRoomEnd, kHallEnd })
        for (const float proud : { -0.0005f, 0.0f, 0.0005f })
        {
            // A solid wall 30 cm thick, its face within half a millimetre of the opening's plane.
            const Aabb3d wall = Box(end.Origin + end.Normal * (proud - 0.15f), Vec3d{ 5.0f, 3.0f, 0.15f });
            EXPECT_TRUE(CastersFrom(wall).empty()) << proud;
        }
}

TEST(LightImageCasters, OneReachingThroughAnOpeningIsCutThere)
{
    const auto inRoom = CastersFrom(Box(kRoomEnd.Origin, kCrate));
    ASSERT_EQ(inRoom.size(), 1u);
    ASSERT_TRUE(inRoom[0].ClipPlane.has_value());
    EXPECT_TRUE(inRoom[0].DoubleSided) << "light comes in through the cut";
    EXPECT_GT(inRoom[0].ClipPlane->SignedDistanceTo(kHallEnd.Origin - kHallEnd.Normal * 0.2f), 0.0f);
    EXPECT_LT(inRoom[0].ClipPlane->SignedDistanceTo(kHallEnd.Origin + kHallEnd.Normal * 0.2f), 0.0f);

    const auto inHall = CastersFrom(Box(kHallEnd.Origin, kCrate));
    ASSERT_EQ(inHall.size(), 1u);
    ASSERT_TRUE(inHall[0].ClipPlane.has_value());
    EXPECT_GT(inHall[0].ClipPlane->SignedDistanceTo(kHallEnd.Origin + kHallEnd.Normal * 0.2f), 0.0f);
    EXPECT_LT(inHall[0].ClipPlane->SignedDistanceTo(kHallEnd.Origin - kHallEnd.Normal * 0.2f), 0.0f);
}

// The plane the carried half is cut at is the entry opening's, carried through the mapping: it must still stand
// off the exit opening's plane, behind it, by about the clearance, where the numbers are thousands of metres big.
TEST(LightImageCasters, TheCutAtTheEntryOpeningHoldsFarFromTheOrigin)
{
    for (const float fromOrigin : { 200.0f, 5000.0f })
    {
        const ApertureFrame entry = MakeApertureFrame(
            Pose(Vec3d{ fromOrigin, 3.0f, -0.7f * fromOrigin }, 30.0f, 0.0f), Vec2d{ 1.0f, 1.5f });
        const ApertureFrame exit = MakeApertureFrame(
            Pose(Vec3d{ -0.6f * fromOrigin, 5.0f, fromOrigin }, 200.0f, 10.0f), Vec2d{ 1.0f, 1.5f });
        const LightPassage passage = MakeLightPassage(entry, exit, ApertureMapping(entry, exit));
        const GpuLightImage image = ImageAt(exit, exit.Origin - exit.Normal * 1.0f);
        const SpotShadowView view = MakeLightImageShadowView(image, {});

        ShadowCasterSet all;
        all.Items.emplace_back().WorldBounds = Box(entry.Origin, kCrate);
        ShadowCasterSet gathered;
        LightImageCasterFilter(view.ViewProjection, passage).Gather(all, gathered);
        ASSERT_EQ(gathered.Items.size(), 1u) << fromOrigin;
        ASSERT_TRUE(gathered.Items[0].ClipPlane.has_value());
        const float clearance = MakeOpeningCut(exit).NormalAndHalfThickness.W;
        const float behindExit = gathered.Items[0].ClipPlane->SignedDistanceTo(exit.Origin);
        EXPECT_LT(behindExit, 0.0f) << fromOrigin;
        EXPECT_GT(behindExit, -2.0f * clearance) << fromOrigin;
    }
}

TEST(LightImageCasters, AHalfAlreadyCutIsCarriedWithItsCut)
{
    ShadowCasterSet all;
    const Vec3d at = kRoomEnd.Origin + kRoomEnd.Normal * 1.5f;
    ShadowCasterItem& half = all.Items.emplace_back();
    half.WorldBounds = Box(at, kCrate);
    half.ClipPlane = Plane::FromNormalAndPoint(kRoomEnd.Right, at);
    const SpotShadowRequest shadow = ShadowOfTheRoomsLight();
    ShadowCasterSet gathered;
    LightImageCasterFilter(shadow.ViewProjection, *shadow.CarriedThrough).Gather(all, gathered);
    ASSERT_EQ(gathered.Items.size(), 1u);
    ASSERT_TRUE(gathered.Items[0].ClipPlane.has_value());
    const Transform3f& mapping = shadow.CarriedThrough->LightsRoomToLitRoom;
    EXPECT_NEAR(gathered.Items[0].ClipPlane->SignedDistanceTo(mapping.TransformPoint(at + kRoomEnd.Right * 0.3f)), 0.3f,
                1.0e-4f);
}
