#include <render/extract/ReflectionCaptureExtraction.h>

#include <core/logging/LoggingProvider.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PresentedWith.h>
#include <render/ShadowResidency.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/transform/TransformHistory.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZonePlacement.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };

// A volume four metres each way from the origin, and whatever a test puts round it.
struct PicturedRoom
{
    LoggingProvider Logging;
    StaticMeshCache MeshCache{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    World Entities;
    StaticMeshComponent Cube;
    StoragePartitionSet Visible;
    RenderViewFrame Main;
    ShadowResidency Shadows;
    ReflectionCaptureFrame Frame;
    ReflectionCaptureExtraction Extraction;

    PicturedRoom()
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<Parent>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<PresentedWith>();
        Entities.RegisterComponent<PointLightComponent>();
        Entities.RegisterComponent<SpotLightComponent>();
        Entities.RegisterComponent<ReflectionVolumeComponent>();
        Visible.Add(kRoom);
        Visible.Add(kHall);

        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        Cube.Mesh = MeshCache.Adopt("cube", mesh);
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        Cube.Materials = MaterialSets.Acquire(slots);
    }

    template <typename Component>
    EntityId Place(const Component& component, const Vec3d& at, StoragePartitionId partition = kRoom)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        WorldTransform transform{};
        transform.Value.Position = at;
        Entities.AddComponent(entity, transform);
        Entities.AddComponent(entity, component);
        return entity;
    }

    EntityId PlaceVolume(const Vec3d& at = Vec3d::Zero(), std::int32_t priority = 0,
                         StoragePartitionId partition = kRoom)
    {
        return Place(ReflectionVolumeComponent{ .HalfExtents = Vec3d(4.0f, 4.0f, 4.0f), .Priority = priority }, at,
                     partition);
    }

    // Leaves the frame's faces to be read.
    void Extract(std::uint32_t faces = kReflectionCubeFaces)
    {
        Frame.BeginFrame();
        Extraction.Extract(ReflectionCaptureInputs{ .Entities = Entities,
                                                    .Visible = Visible,
                                                    .Caches = { MeshCache, Materials, MaterialSets },
                                                    .Main = Main,
                                                    .Shadows = Shadows,
                                                    .FacesPerFrame = faces,
                                                    .Seconds = 1.0f },
                           Frame);
    }

    void TakePicture()
    {
        Extract();
        FinishPicture();
    }

    // Once the faces that are left have been extracted.
    void FinishPicture()
    {
        Frame.Schedule.ConfirmJobDone();
        Extract();
        Frame.Schedule.ConfirmJobDone();
    }

    [[nodiscard]] bool NothingIsOutOfDate()
    {
        Extract();
        return !Frame.Schedule.Job().has_value();
    }

    // How many faces show each entity of the one mesh, told apart by where it stands.
    [[nodiscard]] std::size_t DrawnMeshes() const
    {
        std::size_t drawn = 0;
        for (const RenderViewFrame& face : Frame.Faces())
            drawn += face.Queue.Opaque().size();
        return drawn;
    }

    [[nodiscard]] std::uint32_t LightsInTheFaces() const
    {
        std::uint32_t most = 0;
        for (const RenderViewFrame& face : Frame.Faces())
            most = std::max(most, face.Lights.Count);
        return most;
    }

    void GiveItsShadow(EntityId light)
    {
        const PointLightComponent& component = *Entities.TryGet<PointLightComponent>(light);
        const Vec3d at = Entities.TryGet<WorldTransform>(light)->Value.Position;
        const PointShadowView view = MakePointShadowView(at, component, 1.0f);
        const PointShadowRequest request{ .Key = { .Entity = light },
                                          .LightIndex = 0,
                                          .Score = 1.0f,
                                          .View = view,
                                          .Bounds = Sphere(at, component.Range) };
        Shadows.Update({}, { &request, 1 }, {}, ShadowResidencyBudgets{});
        ASSERT_TRUE(Shadows.RenderedPointSlotOf(request.Key).has_value());
    }
};

const Vec3d kInTheRoom(2.0f, 0.0f, 0.0f);
const Vec3d kPastTheWall(6.0f, 0.0f, 0.0f);
const PointLightComponent kShadowedLamp{ .Range = 10.0f, .CastShadows = true };
} // namespace

TEST(ReflectionCaptureExtraction, AWorldWithoutVolumesDrawsNothing)
{
    PicturedRoom room;
    room.Place(room.Cube, kInTheRoom);
    room.Extract();
    EXPECT_TRUE(room.Frame.Faces().empty());
}

TEST(ReflectionCaptureExtraction, DrawsAsManyFacesAsTheFrameMay)
{
    PicturedRoom room;
    room.PlaceVolume();
    room.Extract(2);
    EXPECT_EQ(room.Frame.Faces().size(), 2u);
    room.Frame.Schedule.ConfirmJobDone();
    room.Extract(6);
    EXPECT_EQ(room.Frame.Faces().size(), 4u);
}

TEST(ReflectionCaptureExtraction, AFrameThatIsNotExtractedDrawsNoFacesOfTheLast)
{
    PicturedRoom room;
    room.PlaceVolume();
    room.Extract();
    room.Frame.BeginFrame();
    EXPECT_TRUE(room.Frame.Faces().empty());
    EXPECT_FALSE(room.Frame.Schedule.Job().has_value());
}

TEST(ReflectionCaptureExtraction, DrawsOnlyWhatStandsStill)
{
    struct Case
    {
        const char* Name;
        std::size_t Drawn;
        void (*Change)(PicturedRoom& room, EntityId cube);
    };
    const std::array<Case, 5> cases{ {
        { "stands still", 1, [](PicturedRoom&, EntityId) {} },
        { "moves", 0,
          [](PicturedRoom& room, EntityId cube) { room.Entities.AddComponent(cube, WorldTransformHistory{}); } },
        { "hangs from what moves", 0,
          [](PicturedRoom& room, EntityId cube) {
              const EntityId door = room.Place(WorldTransformHistory{}, Vec3d::Zero());
              room.Entities.AddComponent(cube, Parent{ door });
          } },
        { "turned off for the bake", 0,
          [](PicturedRoom& room, EntityId cube) {
              room.Entities.TryGet<StaticMeshComponent>(cube)->AffectsBakedLighting = false;
          } },
        { "drawn with a viewer", 0,
          [](PicturedRoom& room, EntityId cube) { room.Entities.AddComponent(cube, PresentedWith{ cube }); } },
    } };
    for (const Case& tried : cases)
    {
        PicturedRoom room;
        room.PlaceVolume();
        tried.Change(room, room.Place(room.Cube, kInTheRoom));
        room.Extract();
        EXPECT_EQ(room.DrawnMeshes(), tried.Drawn) << tried.Name;
    }
}

TEST(ReflectionCaptureExtraction, ALightThatMovesIsNotInThePicture)
{
    PicturedRoom room;
    room.PlaceVolume();
    const EntityId lamp = room.Place(PointLightComponent{ .Range = 10.0f, .CastShadows = false }, kInTheRoom);
    room.Extract();
    EXPECT_EQ(room.LightsInTheFaces(), 1u);

    room.Entities.AddComponent(lamp, WorldTransformHistory{});
    room.Extract();
    EXPECT_EQ(room.LightsInTheFaces(), 0u);
}

TEST(ReflectionCaptureExtraction, ALightWithNoShadowYetIsKeptOnlyInTheRoom)
{
    PicturedRoom inside;
    inside.PlaceVolume();
    inside.Place(kShadowedLamp, kInTheRoom);
    inside.Extract();
    EXPECT_EQ(inside.LightsInTheFaces(), 1u);

    PicturedRoom outside;
    outside.PlaceVolume();
    const EntityId lamp = outside.Place(kShadowedLamp, kPastTheWall);
    outside.Extract();
    EXPECT_EQ(outside.LightsInTheFaces(), 0u);

    outside.GiveItsShadow(lamp);
    outside.Extract();
    EXPECT_EQ(outside.LightsInTheFaces(), 1u);
}

TEST(ReflectionCaptureExtraction, ALightIsDrawnWithTheShadowItHolds)
{
    PicturedRoom room;
    room.PlaceVolume();
    room.GiveItsShadow(room.Place(kShadowedLamp, kInTheRoom));
    room.Extract();
    for (const RenderViewFrame& face : room.Frame.Faces())
    {
        EXPECT_EQ(face.Lights.PointShadowCount, 1u);
        for (const GpuLight& light : std::span(face.Lights.Lights).first(face.Lights.Count))
            EXPECT_EQ(light.ShadowIndex, 0u);
        EXPECT_TRUE(face.PointShadowRequests.empty());
    }
}

TEST(ReflectionCaptureExtraction, TheRoomIsPicturedAgainWhenALightGetsItsShadowAndNotWhenItLosesIt)
{
    PicturedRoom room;
    room.PlaceVolume();
    const EntityId lamp = room.Place(kShadowedLamp, kInTheRoom);
    room.TakePicture();
    EXPECT_TRUE(room.NothingIsOutOfDate());

    room.GiveItsShadow(lamp);
    EXPECT_FALSE(room.NothingIsOutOfDate());
    room.FinishPicture();

    room.Shadows.Reset();
    EXPECT_TRUE(room.NothingIsOutOfDate());
}

TEST(ReflectionCaptureExtraction, APictureTakenWithoutAShadowTheLightOnceHadIsTakenAgainWhenItIsBack)
{
    PicturedRoom room;
    room.PlaceVolume();
    const EntityId lamp = room.Place(kShadowedLamp, kInTheRoom);
    room.GiveItsShadow(lamp);
    room.TakePicture();

    room.Shadows.Reset();
    room.Frame.Schedule.InvalidateAll();
    while (!room.NothingIsOutOfDate())
        room.FinishPicture();

    room.GiveItsShadow(lamp);
    EXPECT_FALSE(room.NothingIsOutOfDate());
}

TEST(ReflectionCaptureExtraction, APictureTakenWithAnOldShadowIsTakenAgainWhenTheShadowIsDrawnAnew)
{
    PicturedRoom room;
    room.PlaceVolume();
    const EntityId lamp = room.Place(kShadowedLamp, kInTheRoom);
    room.GiveItsShadow(lamp);
    room.TakePicture();
    const ShadowCasterEvent moved{ .Change = ShadowCasterEvent::Kind::Changed,
                                   .Bounds = Aabb3d(Vec3d(1, -1, -1), Vec3d(3, 1, 1)) };
    room.Shadows.Update({}, {}, { &moved, 1 }, ShadowResidencyBudgets{});
    EXPECT_TRUE(room.NothingIsOutOfDate());
    room.Frame.Schedule.InvalidateAll();
    while (!room.NothingIsOutOfDate())
        room.FinishPicture();

    room.GiveItsShadow(lamp);
    EXPECT_FALSE(room.NothingIsOutOfDate());
    while (!room.NothingIsOutOfDate())
        room.FinishPicture();
    room.GiveItsShadow(lamp);
    EXPECT_TRUE(room.NothingIsOutOfDate());
}

TEST(ReflectionCaptureExtraction, PicturesAreLitByTheMainViewsSettings)
{
    PicturedRoom room;
    room.PlaceVolume();
    room.Main.Lights.AmbientSky = Vec3d(0.5f, 0.6f, 0.7f);
    room.Main.Lights.SkyEnabled = true;
    room.Main.Lights.AddReflectionVolume(GpuReflectionVolume{});
    room.Extract();
    for (const RenderViewFrame& face : room.Frame.Faces())
    {
        EXPECT_EQ(face.Lights.AmbientSky, room.Main.Lights.AmbientSky);
        EXPECT_TRUE(face.Lights.SkyEnabled);
        EXPECT_EQ(face.Lights.ReflectionVolumeCount, 0u) << "a picture reflects nothing itself";
        EXPECT_FALSE(face.Lights.NeedsReflectionPipelines);
    }
}

TEST(ReflectionCaptureExtraction, AViewGetsThePicturedVolumesOfItsPartitionsInOrderOfPrecedence)
{
    PicturedRoom room;
    room.PlaceVolume(Vec3d(0.0f, 0.0f, 0.0f), 1);
    room.PlaceVolume(Vec3d(1.0f, 0.0f, 0.0f), 2);
    room.PlaceVolume(Vec3d(2.0f, 0.0f, 0.0f), 3, kHall);
    const auto seenIn = [&](const StoragePartitionSet& partitions) {
        RenderLightSet lights;
        room.Extraction.Planner().AppendPictured(partitions, room.Frame.Schedule, ViewDrawn::AfterTheJob, lights);
        std::vector<float> centres;
        for (std::uint32_t index = 0; index < lights.ReflectionVolumeCount; ++index)
            centres.push_back(lights.ReflectionVolumes[index].CapturePoint.X);
        return centres;
    };
    room.Extract();
    EXPECT_TRUE(seenIn(room.Visible).empty()) << "nothing is pictured yet";

    for (int picture = 0; picture < 3; ++picture)
        room.TakePicture();
    StoragePartitionSet onlyTheRoom;
    onlyTheRoom.Add(kRoom);
    EXPECT_EQ(seenIn(room.Visible), (std::vector<float>{ 2.0f, 1.0f, 0.0f }));
    EXPECT_EQ(seenIn(onlyTheRoom), (std::vector<float>{ 1.0f, 0.0f }));
}

TEST(ReflectionCaptureExtraction, OnlyAViewWithAVolumeThatIsOrWillBePicturedMayReflect)
{
    PicturedRoom room;
    room.PlaceVolume(Vec3d(0.0f, 0.0f, 0.0f), 1, kHall);
    const auto mayReflect = [&](const StoragePartitionSet& partitions) {
        RenderLightSet lights;
        room.Extraction.Planner().AppendPictured(partitions, room.Frame.Schedule, ViewDrawn::AfterTheJob, lights);
        return lights.NeedsReflectionPipelines;
    };
    StoragePartitionSet onlyTheRoom;
    onlyTheRoom.Add(kRoom);
    room.Extract(0);
    EXPECT_FALSE(mayReflect(room.Visible)) << "no pictures are taken";
    room.Extract();
    EXPECT_TRUE(mayReflect(room.Visible)) << "its pipelines are built before the picture is done";
    EXPECT_FALSE(mayReflect(onlyTheRoom)) << "the volume stands in the hall";

    room.FinishPicture();
    room.Extract(0);
    EXPECT_TRUE(mayReflect(room.Visible)) << "a picture taken before is still shown";
}

TEST(ReflectionCaptureExtraction, TheRoomIsPicturedAgainWhenAZoneInReachArrivesOrGrows)
{
    PicturedRoom room;
    std::map<std::uint32_t, ZoneHeader> zones;
    ZonePlacement placement;
    placement.ZoneHeldIn = [&zones](StoragePartitionId partition) {
        const auto found = zones.find(partition.Value);
        return found != zones.end() ? &found->second : nullptr;
    };
    room.Entities.SetResource(std::move(placement));
    room.PlaceVolume();
    room.TakePicture();
    EXPECT_TRUE(room.NothingIsOutOfDate());

    zones[kHall.Value] = ZoneHeader{ .Id = ZoneId{ 8 }, .Bounds = Aabb3d(Vec3d(4, -4, -4), Vec3d(12, 4, 4)) };
    EXPECT_FALSE(room.NothingIsOutOfDate());
    room.FinishPicture();
    EXPECT_TRUE(room.NothingIsOutOfDate());

    zones[kHall.Value].Bounds.Max.X += 1.0f;
    EXPECT_FALSE(room.NothingIsOutOfDate());
}
