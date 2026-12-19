// A joint from scene text through the level cook and the zone import, to a door that turns.

#include "../physics/AuthoredJointScene.h"
#include "CookedSmapReaders.h"
#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <world/build/EntityBuildPackage.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kDoor = R"({
  format_version: 3,
  entities: [
    { id: '00000000000000aa',
      components: {
        Transform: { local: { position: [-0.5, 1, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
        collider: { shape: { type: 'box', half_extents: [0.5, 1, 0.1] } } } },
    { id: '00000000000000bb',
      components: {
        Transform: { local: { position: [0.5, 1, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
        collider: { shape: { type: 'box', half_extents: [0.5, 1, 0.05] } },
        RigidBody: { motion: 'dynamic' } } },
    { id: '00000000000000cc',
      components: {
        Transform: { local: { position: [0, 1, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
        PhysicsJoint: { kind: 'hinge', a: '00000000000000aa', b: '00000000000000bb', min_angle: 0, max_angle: 1.5,
                        motor: 'position', motor_target: 1.2 } } },
  ],
})";

class JointCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }
    void SetUp() override
    {
        fs::create_directories(Root / "levels");
        fs::create_directories(Root / "props");
    }
    void TearDown() override
    {
        std::error_code ignored;
        fs::remove_all(Root, ignored);
    }

    void CookInto(AuthoredJointScene& level, const std::string& name)
    {
        const DocumentCookResult result = CookDocument(Root / "levels" / name, Root, 16.0, &Logging);
        ASSERT_TRUE(result.Success) << result.Error;
        const SmapContents contents = ReadCookedScene(result.CookedScenePath);
        EntityBuildPackage package;
        SmapError error;
        ASSERT_TRUE(BuildEntityPackageFromSmap(contents, level.Serializers, package, {}, &error)) << error.Message;
        ZoneImportError refused;
        ASSERT_TRUE(ImportPackageIntoPartition(level.Entities(), level.Schema, package, AuthoredJointScene::kHere, {},
                                               level.Serializers, level.Context, &refused))
            << refused.Message;
    }

    fs::path Root = fs::temp_directory_path()
                  / ("sencha_jointcook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    LoggingProvider Logging;
};
} // namespace

TEST_F(JointCookTest, ADoorCooksLoadsAndTurns)
{
    std::ofstream(Root / "levels/room.sscene") << kDoor;
    AuthoredJointScene level;
    CookInto(level, "room.sscene");
    const EntityId joint = level.Find(PersistentEntityId{ 0xcc });
    ASSERT_TRUE(joint.IsValid());
    EXPECT_EQ(level.Kept(joint).B.Target, PersistentEntityId{ 0xbb });
    level.Tick(180);
    ASSERT_TRUE(level.IsMade(joint));
    EXPECT_NEAR(level.PositionOf(joint), 1.2f, 0.02f);
}

TEST_F(JointCookTest, EachPlacementOfAPrefabHoldsItsOwnDoor)
{
    std::ofstream(Root / "props/door.sscene") << kDoor;
    std::ofstream(Root / "levels/hall.sscene") << R"({
  format_version: 3,
  entities: [],
  instances: [
    { id: '00000000000000f0', source: 'asset://props/door.sscene',
      transform: { position: [5, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] },
      entity_ids: { '00000000000000aa': '0000000000000201', '00000000000000bb': '0000000000000202',
                    '00000000000000cc': '0000000000000203' } },
    { id: '00000000000000f1', source: 'asset://props/door.sscene',
      transform: { position: [-5, 0, 0], rotation: [0, 0.70710678, 0, 0.70710678], scale: [1, 1, 1] },
      entity_ids: { '00000000000000aa': '0000000000000301', '00000000000000bb': '0000000000000302',
                    '00000000000000cc': '0000000000000303' } },
  ],
})";
    AuthoredJointScene level;
    CookInto(level, "hall.sscene");
    level.Tick(180);
    for (const std::uint64_t placed : { 0x200u, 0x300u })
    {
        const EntityId joint = level.Find(PersistentEntityId{ placed + 3 });
        ASSERT_TRUE(joint.IsValid());
        EXPECT_EQ(level.Kept(joint).A.Target, PersistentEntityId{ placed + 1 });
        EXPECT_EQ(level.Kept(joint).B.Target, PersistentEntityId{ placed + 2 });
        ASSERT_TRUE(level.IsMade(joint));
        EXPECT_NEAR(level.PositionOf(joint), 1.2f, 0.02f);
    }
}
