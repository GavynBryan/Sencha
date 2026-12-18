// A floor linked to a wall as a designer links them, cooked and walked through both ways.

#include "CookedScenePackage.h"

#include "../physics/LinkCrossingHost.h"

#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"
#include "operations/LevelSubjects.h"

#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>

namespace
{
namespace fs = std::filesystem;

struct Box
{
    Vec3d Centre;
    Vec3d HalfExtents;
};
constexpr Box kRoomFloor{ { -10, -0.25f, 0 }, { 4, 0.25f, 4 } };
constexpr Box kHallFloor{ { 6, -0.25f, 0 }, { 4, 0.25f, 4 } };
constexpr Box kHallWall{ { 10.25f, 1.2f, 0 }, { 0.25f, 1.2f, 1 } };

class FloorToWallLinkCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path() / ("sencha_floor_to_wall_link_" + std::to_string(std::random_device{}()));
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc) << "{}";
    }

    void TearDown() override
    {
        std::error_code ignored;
        fs::remove_all(Root, ignored);
    }

    static EntityId AddBrush(EditorDocument& zone, const Box& box)
    {
        const EntityId brush = zone.GetScene().CreateBrush(box.Centre, box.HalfExtents);
        zone.GetScene().RefreshDerivedTransforms();
        zone.MarkDirty();
        return brush;
    }

    static LinkFace FaceToLink(const EditorScene& scene, EntityId brush, Vec3d looking)
    {
        return *LinkFaceOf(scene, brush, *FaceToward(scene, brush, looking), {});
    }

    [[nodiscard]] WorldPartitionManifest CookLinkedWorld()
    {
        WorldDocument world(Logging, WorldDocument::UserState::Ignored);
        world.NewWorld("Floor to wall");
        const ZoneId room = world.Manifest().Zones[0].Id;
        const ZoneId hall = world.AddZone(world.Manifest().Graphs[0].Id, "Hall");
        EXPECT_TRUE(world.LoadZone(hall));
        EXPECT_TRUE(world.SetZoneBounds(room, Aabb3d({ -20, -5, -10 }, { -1, 10, 10 })));
        EXPECT_TRUE(world.SetZoneBounds(hall, Aabb3d({ 1, -5, -10 }, { 20, 10, 10 })));
        const EntityId floor = AddBrush(*world.ZoneDocument(room), kRoomFloor);
        (void)AddBrush(*world.ZoneDocument(hall), kHallFloor);
        const EntityId wall = AddBrush(*world.ZoneDocument(hall), kHallWall);
        MakeLinkBetweenFaces(world,
                             { room, FaceToLink(world.ZoneDocument(room)->GetScene(), floor, { 0, 1, 0 }) },
                             { hall, FaceToLink(world.ZoneDocument(hall)->GetScene(), wall, { -1, 0, 0 }) },
                             DockDirectionBoth, nullptr)
            .Command->Execute();
        EXPECT_TRUE(world.SaveWorldAs((Root / "floor_to_wall.sworld").string()));

        const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
        EXPECT_TRUE(cooked.Success) << cooked.Error;
        std::ifstream file(cooked.CookedManifestPath);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        return ReadWorldPartitionManifest(*JsonParse(text), nullptr).value();
    }

    LoggingProvider Logging;
    fs::path Root;
};

TEST_F(FloorToWallLinkCookTest, IsFallenIntoAndWalkedBackOutOf)
{
    const WorldPartitionManifest manifest = CookLinkedWorld();
    LinkCrossingTest::LinkCrossingHost host;
    for (const Box& box : { kRoomFloor, kHallFloor, kHallWall })
        (void)LinkCrossingTest::AddStaticBox(host.Physics, box.HalfExtents, box.Centre);
    for (const ZoneHeader& zone : manifest.Zones)
    {
        const CookedScenePackage scene(Root / zone.CookedSceneRef);
        host.Import(zone.Id, scene.Package, scene.Serializers);
    }
    const CookedScenePackage links(Root / manifest.CookedWorldSceneRef);
    host.ImportLinks(links.Package, links.Serializers);
    host.Movers.RecordSweeps(true);

    const EntityId walker = host.Character(Vec3d{ -13, 0.92f, 0 }, PersistentStoragePartition);
    const auto crossings = [&] { return RelocationSerialOf(host.Runtime.Entities(), walker); };
    const auto walkUntilCrossed = [&](const Vec3d& velocity) {
        const auto before = crossings();
        for (int tick = 0; tick < 180 && crossings() == before; ++tick)
            host.Tick(walker, velocity);
    };
    walkUntilCrossed(Vec3d(3.0f, -4.0f, 0.0f));
    ASSERT_EQ(crossings(), 1u) << "dropped through the middle of the room's floor";
    EXPECT_NEAR(host.Centre(walker).X, 10.0f, 1.0f) << "and out of the hall's wall";

    for (int tick = 0; tick < 60; ++tick)
        host.Tick(walker, Vec3d(-2.0f, -3.0f, 0.0f));
    EXPECT_NEAR(host.Centre(walker).Y, 0.92f, 0.05f) << "standing on the hall's floor";
    EXPECT_LT(host.Centre(walker).X, 9.0f);

    walkUntilCrossed(Vec3d(3.0f, -2.0f, 0.0f));
    ASSERT_EQ(crossings(), 2u) << "into the wall again";
    EXPECT_NEAR(host.Centre(walker).X, -10.0f, 1.0f) << "and up out of the floor";
    EXPECT_GT(host.Centre(walker).Y, 0.0f);
}
} // namespace
