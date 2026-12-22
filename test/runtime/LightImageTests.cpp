#include "../support/CapturedLog.h"
#include "LightImageTestScene.h"
#include "LinkedViewTestScene.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/LightImageSelection.h>
#include <render/LightGpuTypes.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <render/StaticMeshComponent.h>
#include <render/ViewShadowRequests.h>
#include <render/extract/LightImageExtraction.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/pass/MeshForwardPass.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/DisplacedEntities.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <random>
#include <span>
#include <string>
#include <vector>

using namespace LinkedViewTestScene;
using namespace LightImageTestScene;

// Lights carried through links: docs/renderer/linked-lights.md.
namespace
{
ResolvedLink LitLink(std::uint64_t id, const ApertureFrame& a, const ApertureFrame& b, StoragePartitionId partitionA,
                     StoragePartitionId partitionB, std::uint32_t directions = DockDirectionBoth)
{
    ResolvedLink link = Link(id, a, b, partitionA, partitionB, directions);
    link.CarriesLiveLight = true;
    return link;
}

Vec3d PositionOf(const GpuLight& light)
{
    return Vec3d(light.PositionRange.X, light.PositionRange.Y, light.PositionRange.Z);
}

void ExpectAt(const Vec3d& actual, const Vec3d& expected)
{
    EXPECT_NEAR(actual.X, expected.X, 1.0e-4f);
    EXPECT_NEAR(actual.Y, expected.Y, 1.0e-4f);
    EXPECT_NEAR(actual.Z, expected.Z, 1.0e-4f);
}

// The room and the hall joined by one link, seen by an eye in the hall looking at its end.
struct LitRooms
{
    LoggingProvider Logging;
    CapturedLog& Sink = Logging.AddSink<CapturedLog>();
    Logger& Log = Logging.GetLogger("lights");
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets;
    World Entities;
    std::vector<ResolvedLink> Links{ LitLink(1, kRoomEnd, kHallEnd, kRoom, kHall) };
    std::vector<WaitingLinkEnd> Waiting;
    StoragePartitionSet Visible;
    RenderViewRecords Views;
    LinkedViewFrame State;
    RenderViewExtraction Extraction{ &Log };

    [[nodiscard]] std::size_t Dropped() const { return Sink.Count("Lights carried through links dropped"); }
    [[nodiscard]] std::size_t Recovered() const
    {
        return Sink.Count("Lights carried through links are all drawn again");
    }

    LitRooms()
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<PointLightComponent>();
        Entities.RegisterComponent<SpotLightComponent>();
        Entities.RegisterComponent<PersistentIdComponent>();
        for (const StoragePartitionId partition : { PersistentStoragePartition, kRoom, kHall, kCellar })
            Visible.Add(partition);
        LookFrom(Vec3d{ 40.0f, 1.5f, -8.0f }, 180.0f);
    }

    void LookFrom(Vec3d position, float yaw)
    {
        Views.Main().Camera = Eye(position, yaw);
        Views.Main().DirectionProjection = Views.Main().Camera.Projection;
    }

    EntityId Light(StoragePartitionId partition, const Vec3d& at, const PointLightComponent& light = PointOf())
    {
        const EntityId entity = Entities.CreateEntity(partition);
        WorldTransform transform{};
        transform.Value.Position = at;
        Entities.AddComponent(entity, transform);
        Entities.AddComponent(entity, light);
        return entity;
    }

    EntityId LinkEntity(std::uint64_t persistentId)
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent(entity, PersistentIdComponent{ PersistentEntityId{ persistentId } });
        return entity;
    }

    const RenderLightSet& Extract(LinkedViewSettings settings = { .MaxViews = 0 },
                                  std::uint32_t maxImages = kMaxLightImages,
                                  std::uint32_t maxShadowed = kDefaultShadowedLightImages)
    {
        Extraction.ExtractLights(Entities, Visible, Views.Main(), nullptr);
        Extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = Entities,
                .Active = Links,
                .Waiting = Waiting,
                .Caches = RenderExtractCaches{ Meshes, Materials, MaterialSets },
                .Extent = RenderExtent{ 1280, 720 },
                .Settings = settings,
                .Visible = &Visible,
                .MaxLightImages = maxImages,
                .MaxShadowedLightImages = maxShadowed,
            },
            Views, State, nullptr);
        return Views.Main().Lights;
    }

    LightImageCounts Counts() const { return Extraction.LightImagesExtracted(); }
};

bool SameImages(const RenderLightSet& a, const RenderLightSet& b)
{
    return a.LightImageCount == b.LightImageCount
        && std::memcmp(a.LightImages, b.LightImages, a.LightImageCount * sizeof(GpuLightImage)) == 0;
}
} // namespace

TEST(LightImage, ASurfaceIsLitOnlyAlongAPathThroughTheOpening)
{
    const auto image = CarryLightThroughLink({}, MakePointGpuLight(kInFrontOfRoomEnd, PointOf()),
                                             Way(kRoomEnd, kHallEnd));
    ASSERT_TRUE(image.has_value());
    ExpectAt(PositionOf(image->Image.Light), Vec3d{ 40.0f, 1.5f, 3.0f });

    EXPECT_TRUE(LightImageReaches(image->Image, Vec3d{ 40.0f, 1.5f, -3.0f }));
    EXPECT_TRUE(LightImageReaches(image->Image, Vec3d{ 41.9f, 1.5f, -3.0f })) << "the beam widens to 2 m here";
    EXPECT_FALSE(LightImageReaches(image->Image, Vec3d{ 42.1f, 1.5f, -3.0f })) << "past the opening's edge";
    EXPECT_FALSE(LightImageReaches(image->Image, Vec3d{ 43.0f, 1.5f, 0.0f })) << "the wall beside the opening";
    EXPECT_FALSE(LightImageReaches(image->Image, Vec3d{ 40.0f, 1.5f, 1.0f })) << "behind the wall, by the image";
    EXPECT_FALSE(LightImageReaches(image->Image, Vec3d{ 40.0f, 1.5f, 6.0f })) << "behind the image";
    EXPECT_FALSE(LightImageReaches(image->Image, Vec3d{ 45.0f, 1.5f, 3.0f })) << "level with the image: parallel";
}

// The bake and the runtime share one rule: CrossApertureFromFront within the rim.
TEST(LightImage, TheFragmentRuleIsTheCrossingRuleTheBakeUses)
{
    std::mt19937 random(7);
    std::uniform_real_distribution<float> along(-12.0f, 12.0f);
    std::uniform_real_distribution<float> turn(-180.0f, 180.0f);
    int lit = 0;
    for (int round = 0; round < 200; ++round)
    {
        const ApertureFrame far = MakeApertureFrame(
            Pose(Vec3d{ along(random) * 20.0f, along(random), along(random) * 20.0f }, turn(random), turn(random) * 0.4f),
            Vec2d{ 2.0f, 3.0f });
        const Vec3d light = far.Origin - far.Normal * (0.05f + std::abs(along(random))) + far.Right * along(random) * 0.3f
            + far.Up * along(random) * 0.3f;
        const auto image = MakeGpuLightImage(MakePointGpuLight(light, PointOf()), far);
        ASSERT_TRUE(image.has_value());
        for (int point = 0; point < 100; ++point)
        {
            const Vec3d surface = far.Origin + Vec3d{ along(random), along(random), along(random) };
            const auto crossing = CrossAperture(far, surface, light, 100.0f);
            // Within a millimetre of the rim, float order may decide either way.
            if (crossing
                && (std::abs(std::abs(crossing->Coordinates.X) - far.HalfExtents.X) < 2.0e-3f
                    || std::abs(std::abs(crossing->Coordinates.Y) - far.HalfExtents.Y) < 2.0e-3f))
                continue;
            if (std::abs(ApertureSignedDistance(far, surface)) < 1.0e-3f)
                continue;
            const bool crosses =
                CrossApertureFromFront(far, surface, light, -ApertureTolerance::TransmissionInset).has_value();
            EXPECT_EQ(LightImageReaches(*image, surface), crosses) << round << " " << point;
            lit += crosses ? 1 : 0;
        }
    }
    EXPECT_GT(lit, 1000);
}

TEST(LightImage, AnOpeningNoWiderThanItsRimCarriesNothing)
{
    const GpuLight light = MakePointGpuLight(kInFrontOfRoomEnd, PointOf());
    const float rim = ApertureTolerance::TransmissionInset;
    const auto through = [&](Vec2d half) {
        return CarryLightThroughLink({}, light, Way(Aperture(kRoomEnd.Origin, 180.0f, half),
                                                    Aperture(kHallEnd.Origin, 0.0f, half)));
    };
    EXPECT_FALSE(through(Vec2d{ rim, 1.0f }).has_value());
    EXPECT_FALSE(through(Vec2d{ 1.0f, rim }).has_value());
    EXPECT_TRUE(through(Vec2d{ 1.0f, rim * 3.0f }).has_value());
}

TEST(LightImage, ACarriedLightStandsWhereTheSharedMappingPutsIt)
{
    // A floor end looking up and a wall end: a link that tilts up.
    const ApertureFrame floor = MakeApertureFrame(Pose(Vec3d{ 2.0f, 0.0f, 1.0f }, 30.0f, 90.0f), Vec2d{ 1.0f, 1.0f });
    const ApertureFrame wall = Aperture(Vec3d{ -20.0f, 3.0f, 8.0f }, 75.0f, Vec2d{ 1.0f, 1.0f });
    const Transform3f mapping = ApertureMapping(floor, wall);
    const Vec3d above = floor.Origin + floor.Normal * 2.0f + floor.Right * 0.4f;

    const auto point = CarryLightThroughLink({}, MakePointGpuLight(above, PointOf()), Way(floor, wall));
    ASSERT_TRUE(point.has_value());
    ExpectAt(PositionOf(point->Image.Light), mapping.TransformPoint(above));
    EXPECT_FLOAT_EQ(point->Image.Light.PositionRange.W, 10.0f) << "unit scale keeps the range";

    SpotLightComponent spot{};
    const Vec3d down = floor.Normal * -1.0f;
    const auto beam = CarryLightThroughLink({}, MakeSpotGpuLight(above, down, spot), Way(floor, wall));
    ASSERT_TRUE(beam.has_value());
    const Vec4& axis = beam->Image.Light.DirectionCone;
    ExpectAt(Vec3d(axis.X, axis.Y, axis.Z), mapping.Rotation.RotateVector(down));
    ExpectAt(Vec3d(axis.X, axis.Y, axis.Z), wall.Normal);
    EXPECT_EQ(beam->Image.Light.ShadowIndex, UINT32_MAX);
}

TEST(LightImage, ALightWhoseReachStopsShortOfTheOpeningHasNoImage)
{
    const LightImageWay way = Way(kRoomEnd, kHallEnd);
    const auto has = [&](const GpuLight& light) { return CarryLightThroughLink({}, light, way).has_value(); };
    EXPECT_TRUE(has(MakePointGpuLight(kInFrontOfRoomEnd, PointOf(3.1f))));
    EXPECT_FALSE(has(MakePointGpuLight(kInFrontOfRoomEnd, PointOf(3.0f)))) << "its range ends at the opening";
    EXPECT_FALSE(has(MakePointGpuLight(Vec3d{ 0.0f, 1.5f, -1.0f }, PointOf()))) << "behind the opening";

    SpotLightComponent spot{};
    spot.OuterAngleDegrees = 20.0f;
    EXPECT_TRUE(has(MakeSpotGpuLight(kInFrontOfRoomEnd, Vec3d{ 0.0f, 0.0f, -1.0f }, spot)));
    EXPECT_FALSE(has(MakeSpotGpuLight(kInFrontOfRoomEnd, Vec3d{ 0.0f, 0.0f, 1.0f }, spot))) << "aimed away";
}

TEST(LightImage, TheReachBoxHoldsEveryPointTheImageLights)
{
    std::mt19937 random(11);
    std::uniform_real_distribution<float> offset(-9.0f, 9.0f);
    std::uniform_real_distribution<float> depth(0.01f, 6.0f);
    SpotLightComponent spot{};
    spot.OuterAngleDegrees = 40.0f;
    int lit = 0;
    for (int round = 0; round < 100; ++round)
    {
        const Vec3d at{ offset(random) * 0.2f, 1.5f, depth(random) };
        const bool isSpot = round % 2 == 0;
        const auto image = CarryLightThroughLink(
            {}, isSpot ? MakeSpotGpuLight(at, Vec3d{ 0.0f, 0.0f, -1.0f }, spot) : MakePointGpuLight(at, PointOf()),
            Way(kRoomEnd, kHallEnd));
        ASSERT_TRUE(image.has_value());
        const GpuLight& light = image->Image.Light;
        for (int point = 0; point < 200; ++point)
        {
            const Vec3d surface = kHallEnd.Origin + Vec3d{ offset(random), offset(random), offset(random) };
            const Vec3d path = surface - PositionOf(light);
            const float distance = path.Magnitude();
            const Vec3d axis(light.DirectionCone.X, light.DirectionCone.Y, light.DirectionCone.Z);
            if (!LightImageReaches(image->Image, surface) || distance >= 10.0f
                || (isSpot && path.Dot(axis) < distance * light.DirectionCone.W))
                continue;
            ++lit;
            EXPECT_TRUE(image->Reach.Contains(surface)) << round << " " << point;
        }
    }
    EXPECT_GT(lit, 200);
}

TEST(LightImageExtraction, ALightOnOneSideIsCarriedIntoTheOther)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    const RenderLightSet& lights = rooms.Extract();
    EXPECT_EQ(lights.Count, 0u) << "the light itself is out of the eye's sight, and an image takes no slot of its kind";
    ASSERT_EQ(lights.LightImageCount, 1u);
    ExpectAt(PositionOf(lights.LightImages[0].Light), Vec3d{ 40.0f, 1.5f, 3.0f });
    EXPECT_EQ(rooms.Counts().Candidates, 1u);
    EXPECT_EQ(rooms.Counts().Packed, 1u);
}

// docs/renderer/linked-lights.md, "Which links carry light".
TEST(LightImageExtraction, ALinkThatDoesNotCarryLiveLightGivesNoViewAnImage)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.Links[0].CarriesLiveLight = false;
    rooms.LookFrom(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
    EXPECT_FALSE(AnyLinkCarriesLiveLight(rooms.Links));
    (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 });
    ASSERT_EQ(rooms.Views.Count(), 2u) << "the link is still seen through";
    EXPECT_EQ(rooms.Views[1].Lights.LightImageCount, 0u);
    EXPECT_EQ(rooms.Views.Main().Lights.LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);

    rooms.Links[0].CarriesLiveLight = true;
    (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 });
    EXPECT_EQ(rooms.Views[1].Lights.LightImageCount, 1u);
}

// docs/renderer/linked-lights.md, "Shadows".
TEST(LightImageExtraction, EachViewAsksForTheShadowsOfTheImagesItDraws)
{
    LitRooms rooms;
    PointLightComponent casts = PointOf();
    casts.CastShadows = true;
    const EntityId light = rooms.Light(kRoom, kInFrontOfRoomEnd, casts);
    rooms.Light(kRoom, kInFrontOfRoomEnd + Vec3d{ 0.5f, 0.0f, 0.0f });
    // An eye in the room looking through the link, so two views draw both images.
    rooms.LookFrom(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
    (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 });
    ASSERT_EQ(rooms.Views.Count(), 2u);
    const RenderViewFrame& hall = rooms.Views[1];
    ASSERT_EQ(hall.Lights.LightImageCount, 2u);
    ASSERT_EQ(hall.LightImageShadowRequests.size(), 1u) << "the light that casts none asks for none";
    const SpotShadowRequest& request = hall.LightImageShadowRequests[0];
    EXPECT_EQ(request.Key.Entity, light);
    EXPECT_NEAR(hall.Lights.LightImages[request.LightIndex].Light.PositionRange.X, 40.0f, 1.0e-3f);
    EXPECT_GT(request.Score, 0.0f);
    EXPECT_TRUE(request.CarriedThrough.has_value());

    rooms.Links[0].CarriesLiveLight = false;
    (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 });
    EXPECT_TRUE(rooms.Views.Main().LightImageShadowRequests.empty());
    EXPECT_TRUE(rooms.Views[1].LightImageShadowRequests.empty());
}

TEST(LightImageExtraction, AZoneOutOfSightOrALinkGoneAsksForNoShadow)
{
    LitRooms rooms;
    PointLightComponent casts = PointOf();
    casts.CastShadows = true;
    rooms.Light(kRoom, kInFrontOfRoomEnd, casts);
    const auto asked = [&rooms] {
        (void)rooms.Extract();
        return rooms.Views.Main().LightImageShadowRequests.size();
    };
    EXPECT_EQ(asked(), 1u);
    for (const StoragePartitionId zone : { kRoom, kHall })
    {
        rooms.Visible.Remove(zone);
        EXPECT_EQ(asked(), 0u);
        rooms.Visible.Add(zone);
    }
    EXPECT_EQ(asked(), 1u);
    rooms.Links.clear();
    rooms.Waiting = { WaitingLinkEnd{ .Id = LinkId{ 1 }, .Frame = kRoomEnd } };
    EXPECT_EQ(asked(), 0u);
}

TEST(LightImageExtraction, WithNoShadowsAllowedAnImageIsTheOneOfALightThatCastsNone)
{
    LitRooms plain;
    LitRooms casting;
    PointLightComponent casts = PointOf();
    casts.CastShadows = true;
    // Close enough that a shadowed image would lose its steepest light.
    const Vec3d close = kRoomEnd.Origin + kRoomEnd.Normal * 0.05f;
    plain.Light(kRoom, close);
    casting.Light(kRoom, close, casts);
    ASSERT_EQ(plain.Extract().LightImageCount, 1u);
    EXPECT_FALSE(SameImages(plain.Views.Main().Lights, casting.Extract()));
    EXPECT_TRUE(SameImages(plain.Views.Main().Lights, casting.Extract({ .MaxViews = 0 }, kMaxLightImages, 0)));
    EXPECT_TRUE(casting.Views.Main().LightImageShadowRequests.empty());
}

// The mesh pass builds the light image pipelines when this flag is set, ahead of the first image.
TEST(LightImageExtraction, ImagesMayAppearWhileALinkIsSetToCarryLightWhetherOrNotOneDoes)
{
    LitRooms rooms;
    const RenderLightSet& lights = rooms.Extract();
    EXPECT_TRUE(lights.LightImagesMayAppear);
    EXPECT_EQ(lights.LightImageCount, 0u);

    (void)rooms.Extract({ .MaxViews = 0 }, 0);
    EXPECT_FALSE(lights.LightImagesMayAppear) << "render.light_images.max at 0 allows no image";

    rooms.Links[0].CarriesLiveLight = false;
    (void)rooms.Extract();
    EXPECT_FALSE(lights.LightImagesMayAppear);

    rooms.Links[0].CarriesLiveLight = true;
    (void)rooms.Extract();
    EXPECT_TRUE(lights.LightImagesMayAppear);
    rooms.Links.clear();
    (void)rooms.Extract();
    EXPECT_FALSE(lights.LightImagesMayAppear) << "the link that carried light has gone";
}

TEST(LightImagePipelines, AreNeededOnceAnImageMayAppearButUsedOnlyWhenOneIsDrawn)
{
    LitRooms rooms;
    rooms.Links[0].CarriesLiveLight = false;
    EXPECT_FALSE(NeedsLightImageFamily(rooms.Extract()));

    rooms.Links[0].CarriesLiveLight = true;
    EXPECT_TRUE(NeedsLightImageFamily(rooms.Extract()));
    EXPECT_EQ(LightImageVariantOf(rooms.Views.Main().Lights), 0u) << "no light is near the link yet";

    rooms.Light(kRoom, kInFrontOfRoomEnd);
    EXPECT_EQ(LightImageVariantOf(rooms.Extract()), 1u);

    RenderLightSet filledByHand;
    filledByHand.LightImageCount = 1;
    EXPECT_TRUE(NeedsLightImageFamily(filledByHand)) << "an image drawn unannounced still gets its pipelines";
}

TEST(LightImageExtraction, OfTwoLinksOnlyTheOneThatCarriesLiveLightCarriesIt)
{
    // Each light reaches only the room end before it; the dark link's hall end is at x 40, the lit one's at 44.
    LitRooms rooms;
    rooms.Links[0].CarriesLiveLight = false;
    rooms.Links.push_back(LitLink(2, Aperture(Vec3d{ 10.0f, 1.5f, 0.0f }, 180.0f),
                                  Aperture(Vec3d{ 44.0f, 1.5f, 0.0f }, 0.0f), kRoom, kHall));
    rooms.Light(kRoom, kInFrontOfRoomEnd, PointOf(4.0f));
    rooms.Light(kRoom, Vec3d{ 10.0f, 1.5f, 3.0f }, PointOf(4.0f));
    const RenderLightSet& lights = rooms.Extract();
    ASSERT_EQ(lights.LightImageCount, 1u);
    ExpectAt(PositionOf(lights.LightImages[0].Light), Vec3d{ 44.0f, 1.5f, 3.0f });
    EXPECT_EQ(rooms.Counts().Candidates, 1u);
}

TEST(LightImageExtraction, LightCrossesOnlyTheWaysTheLinkAllows)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.Links = { LitLink(1, kRoomEnd, kHallEnd, kRoom, kHall, DockDirectionAToB) };
    EXPECT_EQ(rooms.Extract().LightImageCount, 1u);
    rooms.Links = { LitLink(1, kRoomEnd, kHallEnd, kRoom, kHall, DockDirectionBToA) };
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);
}

TEST(LightImageExtraction, ALinkInsideOneZoneCarriesTheSameImageAsOneBetweenTwo)
{
    LitRooms between;
    between.Light(kRoom, kInFrontOfRoomEnd);
    LitRooms inside;
    inside.Links = { LitLink(1, kRoomEnd, kHallEnd, kRoom, kRoom) };
    inside.Light(kRoom, kInFrontOfRoomEnd);
    ASSERT_EQ(between.Extract().LightImageCount, 1u);
    EXPECT_TRUE(SameImages(between.Extract(), inside.Extract()));
}

TEST(LightImageExtraction, OnlyAnAuthoredLinkKeepsABakedLightFlagged)
{
    PointLightComponent baked = PointOf();
    baked.BakeContribution = LightBakeContribution::Direct;
    constexpr std::uint64_t runtimeBit = 1ull << 63;

    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd, baked);
    // The link's own id says nothing: only its entity's persistent id does.
    rooms.Links[0].Id = LinkId{ runtimeBit | 5u };
    rooms.Links[0].Link = rooms.LinkEntity(77);
    ASSERT_EQ(rooms.Extract().LightImageCount, 1u);
    EXPECT_NE(rooms.Views.Main().Lights.LightImages[0].Light.Type & kGpuLightBakedBit, 0u);

    rooms.Links[0].Id = LinkId{ 5 };
    rooms.Links[0].Link = rooms.LinkEntity(runtimeBit | 77u);
    ASSERT_EQ(rooms.Extract().LightImageCount, 1u);
    EXPECT_EQ(rooms.Views.Main().Lights.LightImages[0].Light.Type & kGpuLightBakedBit, 0u);

    LitRooms live;
    live.Light(kRoom, kInFrontOfRoomEnd);
    live.Links[0].Link = live.LinkEntity(77);
    ASSERT_EQ(live.Extract().LightImageCount, 1u);
    EXPECT_EQ(live.Views.Main().Lights.LightImages[0].Light.Type & kGpuLightBakedBit, 0u);
}

TEST(LightImageExtraction, AZoneOutOfSightGivesAndTakesNoImage)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.Visible.Remove(kRoom);
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);

    rooms.Visible.Add(kRoom);
    rooms.Visible.Remove(kHall);
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);
}

TEST(LightImageExtraction, ALinkWaitingOnItsOtherZoneCarriesNothing)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.Links.clear();
    rooms.Waiting = { WaitingLinkEnd{ .Id = LinkId{ 1 }, .Frame = kRoomEnd } };
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);
}

TEST(LightImageExtraction, DisabledAndDarkLightsAreNotCarried)
{
    LitRooms rooms;
    PointLightComponent off = PointOf();
    off.Enabled = false;
    rooms.Light(kRoom, kInFrontOfRoomEnd, off);
    rooms.Light(kRoom, kInFrontOfRoomEnd, PointOf(10.0f, 0.0f));
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u);
}

// A light stored in the cellar and standing in the room goes through the room's end only.
TEST(LightImageExtraction, ALightIsTakenWhereItStandsNotWhereItIsStored)
{
    LitRooms rooms;
    const EntityId bolt = rooms.Light(kCellar, kInFrontOfRoomEnd);
    EXPECT_EQ(rooms.Extract().LightImageCount, 0u) << "it stands in the cellar, which no link leaves";

    rooms.Entities.AddResource<DisplacedEntities>();
    ASSERT_TRUE(rooms.Entities.GetResource<DisplacedEntities>().Record(rooms.Entities, std::span(&bolt, 1),
                                                                       rooms.Links[0].ZoneA, kRoom));
    EXPECT_EQ(rooms.Extract().LightImageCount, 1u);

    // Stored in the room, standing in the cellar: gone from the room.
    LitRooms left;
    const EntityId other = left.Light(kRoom, kInFrontOfRoomEnd);
    left.Entities.AddResource<DisplacedEntities>();
    ASSERT_TRUE(left.Entities.GetResource<DisplacedEntities>().Record(left.Entities, std::span(&other, 1),
                                                                      ZoneId{ 0x105u }, kCellar));
    EXPECT_EQ(left.Extract().LightImageCount, 0u);
}

TEST(LightImageExtraction, APersistentLightIsCarriedOnceByEachLinkItStandsBefore)
{
    LitRooms rooms;
    rooms.Links.push_back(LitLink(2, Aperture(Vec3d{ 100.0f, 1.5f, 0.0f }, 180.0f), kHallEnd, kRoom, kHall));
    rooms.Light(PersistentStoragePartition, kInFrontOfRoomEnd);
    EXPECT_EQ(rooms.Extract().LightImageCount, 1u);
}

TEST(LightImageExtraction, AnImageSeenThroughALinkIsDrawnThereAndCarriedNoFurther)
{
    // Facing ends 4 m apart with a light between, off the axis: one image out of each, whatever
    // the depth of view, never an image of an image.
    LitRooms corridor;
    corridor.Links = { LitLink(1, Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f), Aperture(Vec3d{ 0.0f, 1.5f, 4.0f }, 0.0f),
                               kRoom, kRoom) };
    corridor.Light(kRoom, Vec3d{ 0.5f, 1.5f, 1.0f }, PointOf(50.0f));
    corridor.LookFrom(Vec3d{ 0.0f, 1.5f, 3.0f }, 0.0f);
    (void)corridor.Extract(LinkedViewSettings{ .MaxViews = 4, .MaxDepth = 4 });
    ASSERT_EQ(corridor.Views.Count(), 5u);
    for (std::size_t record = 0; record < corridor.Views.Count(); ++record)
    {
        const RenderLightSet& lights = corridor.Views[record].Lights;
        EXPECT_GE(lights.LightImageCount, 1u) << record;
        EXPECT_LE(lights.LightImageCount, 2u) << record;
        for (std::uint32_t image = 0; image < lights.LightImageCount; ++image)
        {
            const float z = PositionOf(lights.LightImages[image].Light).Z;
            EXPECT_TRUE(std::abs(z - 5.0f) < 1.0e-3f || std::abs(z + 3.0f) < 1.0e-3f) << z;
        }
    }
}

TEST(LightImageExtraction, ALinkedViewTakesTheImagesOfItsOwnZone)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.LookFrom(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
    (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 });
    ASSERT_EQ(rooms.Views.Count(), 2u);
    ASSERT_EQ(rooms.Views[1].Lights.LightImageCount, 1u);
    ExpectAt(PositionOf(rooms.Views[1].Lights.LightImages[0].Light), Vec3d{ 40.0f, 1.5f, 3.0f });
    EXPECT_EQ(rooms.Views.Main().Lights.LightImageCount, 0u) << "the hall is out of the main eye's sight";
}

TEST(LightImageCap, ImagesPastTheCapAreDroppedCountedAndLoggedOnceAtEachEnd)
{
    LitRooms rooms;
    std::vector<EntityId> lights;
    for (std::uint32_t light = 0; light < kMaxLightImages; ++light)
        lights.push_back(rooms.Light(kRoom, kInFrontOfRoomEnd, PointOf(10.0f, 1.0f + static_cast<float>(light))));
    EXPECT_EQ(rooms.Extract().LightImageCount, kMaxLightImages);
    EXPECT_EQ(rooms.Counts().Dropped(), 0u) << "filling the cap drops nothing";
    EXPECT_EQ(rooms.Dropped(), 0u);

    const EntityId dimmest = rooms.Light(kRoom, kInFrontOfRoomEnd, PointOf(10.0f, 0.5f));
    for (int frame = 0; frame < 3; ++frame)
    {
        const RenderLightSet& drawn = rooms.Extract();
        ASSERT_EQ(drawn.LightImageCount, kMaxLightImages);
        EXPECT_EQ(rooms.Counts().Candidates, kMaxLightImages + 1);
        EXPECT_EQ(rooms.Counts().Dropped(), 1u);
        for (const GpuLightImage& image : drawn.LightImages)
            EXPECT_GE(image.Light.ColorIntensity.W, 1.0f) << "the one lighting least goes";
    }
    EXPECT_EQ(rooms.Dropped(), 1u);
    EXPECT_EQ(rooms.Recovered(), 0u);

    rooms.Entities.DestroyEntity(dimmest);
    (void)rooms.Extract();
    (void)rooms.Extract();
    EXPECT_EQ(rooms.Counts().Dropped(), 0u);
    EXPECT_EQ(rooms.Dropped(), 1u);
    EXPECT_EQ(rooms.Recovered(), 1u);
}

TEST(LightImageCap, ARunOfDropsEndsWhenTheLastLinkGoes)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    (void)rooms.Extract({ .MaxViews = 0 }, 1);
    EXPECT_EQ(rooms.Counts().Dropped(), 1u);
    EXPECT_EQ(rooms.Dropped(), 1u);
    rooms.Links.clear();
    for (int frame = 0; frame < 3; ++frame)
        (void)rooms.Extract();
    EXPECT_EQ(rooms.Recovered(), 1u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);
}

TEST(LightImageCap, AZeroBudgetCarriesNothingAndLogsNoDrop)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    rooms.LookFrom(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
    for (int frame = 0; frame < 3; ++frame)
        (void)rooms.Extract(LinkedViewSettings{ .MaxViews = 1 }, 0);
    ASSERT_EQ(rooms.Views.Count(), 2u);
    EXPECT_EQ(rooms.Views[1].Lights.LightImageCount, 0u);
    EXPECT_EQ(rooms.Views.Main().Lights.LightImageCount, 0u);
    EXPECT_EQ(rooms.Counts().Candidates, 0u);
    EXPECT_EQ(rooms.Counts().Dropped(), 0u);
    EXPECT_EQ(rooms.Dropped(), 0u);
}

TEST(LightImageCap, ARunOfDropsEndsWhenTheBudgetFallsToZero)
{
    LitRooms rooms;
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    (void)rooms.Extract({ .MaxViews = 0 }, 0);
    EXPECT_EQ(rooms.Dropped(), 0u);
    rooms.Light(kRoom, kInFrontOfRoomEnd);
    (void)rooms.Extract({ .MaxViews = 0 }, 1);
    EXPECT_EQ(rooms.Dropped(), 1u);
    for (int frame = 0; frame < 3; ++frame)
        (void)rooms.Extract({ .MaxViews = 0 }, 0);
    EXPECT_EQ(rooms.Recovered(), 1u);
}

TEST(LightImageCap, ImagesNeverTakeAnOrdinaryLightsSlot)
{
    LitRooms rooms;
    for (std::uint32_t light = 0; light < kMaxForwardLights; ++light)
        rooms.Light(kHall, kInFrontOfHallEnd);
    for (std::uint32_t light = 0; light < kMaxLightImages; ++light)
        rooms.Light(kRoom, kInFrontOfRoomEnd);
    const RenderLightSet& lights = rooms.Extract();
    EXPECT_EQ(lights.Count, kMaxForwardLights);
    EXPECT_EQ(rooms.Views.Main().LightCounts.DroppedAtCap(), 0u);
    EXPECT_EQ(lights.LightImageCount, kMaxLightImages);
}

namespace
{
struct Ranking
{
    StoragePartitionSet Partitions;
    LightImageSelection Selection;
    CameraRenderData Camera = Eye(Vec3d{ 40.0f, 1.5f, -8.0f }, 180.0f);

    Ranking() { Partitions.Add(kHall); }

    // The image of a light `depth` metres before an end `aside` metres to the eye's left of the hall's.
    static LightImageCandidate Candidate(std::uint32_t entity, std::uint64_t link, float aside = 0.0f,
                                         float intensity = 1.0f, float range = 10.0f)
    {
        LightImageWay way = Way(kRoomEnd, Aperture(kHallEnd.Origin + Vec3d{ aside, 0.0f, 0.0f }, 0.0f));
        way.Link = LinkId{ link };
        return *CarryLightThroughLink(RenderEntityKey{ .Entity = EntityId{ entity, 1 } },
                                      MakePointGpuLight(kInFrontOfRoomEnd, PointOf(range, intensity)), way);
    }

    float Best(std::span<const LightImageCandidate> candidates)
    {
        RenderLightSet lights;
        Selection.Select(candidates, Partitions, Camera, {}, 1, lights);
        EXPECT_EQ(lights.LightImageCount, 1u);
        return lights.LightImages[0].Light.PositionRange.X;
    }
};
} // namespace

TEST(LightImageRank, AnOpeningOnScreenComesBeforeABrighterOneOffIt)
{
    // Past the left edge of the screen, its wide light still reaching in.
    const std::array candidates{ Ranking::Candidate(1, 1, 12.0f, 50.0f, 40.0f), Ranking::Candidate(2, 2, 0.0f, 1.0f, 4.0f) };
    Ranking rank;
    ASSERT_TRUE(rank.Camera.ViewFrustum.IntersectsAabb(candidates[0].Reach));
    EXPECT_NEAR(rank.Best(candidates), 40.0f, 1.0e-3f);
}

TEST(LightImageRank, MoreLitScreenThenMoreLightThenTheLinkDecide)
{
    Ranking rank;
    // Longer range, more of the screen.
    EXPECT_NEAR(rank.Best(std::array{ Ranking::Candidate(1, 1, 0.5f, 9.0f, 4.0f),
                                      Ranking::Candidate(2, 2, 0.0f, 1.0f, 7.0f) }),
                40.0f, 1.0e-3f);
    const auto twins = [](float first, float second) {
        LightImageCandidate a = Ranking::Candidate(1, 2, 0.0f, first);
        LightImageCandidate b = Ranking::Candidate(2, 1, 0.0f, second);
        b.Image.Light.PositionRange.X = 41.0f;
        return std::array{ a, b };
    };
    // One area from here on: both boxes are the same.
    rank = {};
    EXPECT_NEAR(rank.Best(twins(3.0f, 2.0f)), 40.0f, 1.0e-3f);
}

TEST(LightImageRank, EqualImagesGoToLastFramesThenToTheLowerLinkWhateverTheirOrder)
{
    const LightImageCandidate low = Ranking::Candidate(9, 1);
    LightImageCandidate high = Ranking::Candidate(3, 2);
    // Told apart by colour alone, which ranks nothing.
    high.Image.Light.ColorIntensity.X = 0.25f;
    const auto red = [](Ranking& rank, std::span<const LightImageCandidate> candidates) {
        RenderLightSet lights;
        rank.Selection.Select(candidates, rank.Partitions, rank.Camera, {}, 1, lights);
        (void)rank.Selection.FinishFrame();
        return lights.LightImages[0].Light.ColorIntensity.X;
    };
    Ranking fresh;
    EXPECT_EQ(red(fresh, std::array{ high, low }), 1.0f);
    Ranking reversed;
    EXPECT_EQ(red(reversed, std::array{ low, high }), 1.0f);

    Ranking held;
    EXPECT_EQ(red(held, std::array{ high }), 0.25f);
    EXPECT_EQ(red(held, std::array{ low, high }), 0.25f) << "it held the slot";
    (void)held.Selection.FinishFrame();
    EXPECT_EQ(red(held, std::array{ low, high }), 1.0f) << "a frame without it forgets";
}

namespace
{
// A shadow-casting image whose reach is `reach`, of a light `intensity` bright, carried by link `link`.
LightImageCandidate ShadowedImage(std::uint32_t entity, std::uint64_t link, float intensity, const Aabb3d& reach)
{
    LightImageWay way = Way(kRoomEnd, kHallEnd);
    way.Link = LinkId{ link };
    LightImageCandidate candidate = *CarryLightThroughLink(
        RenderEntityKey{ .Entity = EntityId{ entity, 1 } },
        MakePointGpuLight(kInFrontOfRoomEnd, PointOf(10.0f, intensity)), way, LightShadowSettings{});
    candidate.Reach = reach;
    return candidate;
}

// The entities of the images that keep their shadow when only one may, out of what the main view's selection asked.
std::vector<std::uint32_t> ImagesKeptTheirShadow(std::span<const LightImageCandidate> candidates,
                                                 std::uint32_t maxShadowed)
{
    Ranking rank;
    RenderViewFrame main;
    rank.Selection.Select(candidates, rank.Partitions, rank.Camera, {}, kMaxLightImages, main.Lights,
                          &main.LightImageShadowRequests);
    ViewShadowRequests requests;
    requests.Merge(main, {}, maxShadowed);
    std::vector<std::uint32_t> kept;
    for (const SpotShadowRequest& request : requests.LightImages())
        kept.push_back(request.Key.Entity.Index);
    return kept;
}
} // namespace

// docs/renderer/linked-lights.md, "Choosing": a shadow is worth the light and the screen it lights.
TEST(LightImageRank, AShadowGoesToTheImageThatLightsMoreOfTheViewNotTheBrighterLight)
{
    const Vec3d ahead{ 40.0f, 1.5f, -2.0f };
    const Aabb3d fillsTheView(ahead - Vec3d{ 30.0f, 30.0f, 0.5f }, ahead + Vec3d{ 30.0f, 30.0f, 0.5f });
    const Aabb3d aSliver(ahead - Vec3d{ 0.05f, 0.05f, 0.05f }, ahead + Vec3d{ 0.05f, 0.05f, 0.05f });
    const std::array filling{ ShadowedImage(1, 1, 1.0f, fillsTheView), ShadowedImage(2, 2, 50.0f, aSliver) };
    EXPECT_EQ(ImagesKeptTheirShadow(filling, 1), std::vector<std::uint32_t>{ 1 });
    const std::array reversed{ filling[1], filling[0] };
    EXPECT_EQ(ImagesKeptTheirShadow(reversed, 1), std::vector<std::uint32_t>{ 1 });
}

TEST(LightImageRank, ImagesWorthTheSameShadowAreToldApartByTheirKeyWhateverTheirOrder)
{
    const Vec3d ahead{ 40.0f, 1.5f, -2.0f };
    const Aabb3d reach(ahead - Vec3d{ 1.0f, 1.0f, 0.5f }, ahead + Vec3d{ 1.0f, 1.0f, 0.5f });
    const std::array twins{ ShadowedImage(7, 1, 3.0f, reach), ShadowedImage(4, 1, 3.0f, reach) };
    const std::array swapped{ twins[1], twins[0] };
    EXPECT_EQ(ImagesKeptTheirShadow(twins, 1), ImagesKeptTheirShadow(swapped, 1));
    EXPECT_EQ(ImagesKeptTheirShadow(twins, 1).size(), 1u);
}
