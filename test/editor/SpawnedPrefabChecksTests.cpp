#include "document/BrushComponents.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityNameComponent.h"
#include "document/WorldDocument.h"
#include "workspace/SpawnedPrefabChecks.h"

#include <core/logging/LoggingProvider.h>
#include <projectile/Projectile.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// A prefab the game spawns whole is reported while anything stands beside its
// root, and stops being reported once it is fixed, renamed or deleted.
namespace
{
    namespace fs = std::filesystem;

    class SpawnedPrefabChecksTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path() / ("sencha_spawned_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root / "prefabs");
            fs::create_directories(Root / "worlds");
        }

        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        static EntityId Named(EditorScene& scene, EntityId entity, const char* name)
        {
            scene.SetComponent(entity, EntityNameComponent{ InlineString<64>(name) });
            return entity;
        }

        static EntityId AuthorBolt(EditorScene& scene)
        {
            const EntityId body = Named(scene, scene.CreateEntity(Vec3d{ 0, 0, 0 }), "Bolt");
            scene.GetRegistry().Components.AddComponent(body, Projectile{});
            return body;
        }

        // A projectile, and a glow at the top next to it.
        void SaveBolt(EditorDocument& document, const std::string& rel)
        {
            document.SetContentRoots({ Root });
            EditorScene& scene = document.GetScene();
            (void)AuthorBolt(scene);
            (void)Named(scene, scene.CreateEntity(Vec3d{ 1, 0, 0 }), "Glow");
            ASSERT_TRUE(document.SaveAs((Root / rel).generic_string()));
        }

        fs::path Root;
        LoggingProvider Logging;
    };
}

TEST_F(SpawnedPrefabChecksTest, ABrushBesideTheRootIsToBecomeAMeshOrMoveOut)
{
    EditorDocument bolt(Logging);
    bolt.SetContentRoots({ Root });
    EditorScene& scene = bolt.GetScene();
    (void)AuthorBolt(scene);
    (void)Named(scene, scene.CreateBrush(Vec3d{ 2, 0, 0 }), "Wall");
    ASSERT_TRUE(bolt.SaveAs((Root / "prefabs/bolt.sscene").generic_string()));

    const std::vector<Problem> problems = SpawnedPrefabProblems(bolt);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_NE(problems[0].Message.find("Turn 'Wall' into a mesh or move it out of the prefab"), std::string::npos)
        << problems[0].Message;
    EXPECT_EQ(problems[0].Message.find("Parent 'Wall'"), std::string::npos) << problems[0].Message;
}

TEST_F(SpawnedPrefabChecksTest, ASensorVolumeIsToStopCookingItsFaces)
{
    EditorDocument bolt(Logging);
    bolt.SetContentRoots({ Root });
    EditorScene& scene = bolt.GetScene();
    const EntityId sensor = Named(scene, scene.CreateBrush(Vec3d{ 0, 0, 0 }), "Reach");
    scene.GetRegistry().Components.AddComponent(sensor, VolumeSensor{});
    ASSERT_TRUE(scene.SetParent(sensor, AuthorBolt(scene)));
    ASSERT_TRUE(bolt.SaveAs((Root / "prefabs/bolt.sscene").generic_string()));

    const std::vector<Problem> problems = SpawnedPrefabProblems(bolt);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_NE(problems[0].Message.find("Turn off Visible in game"), std::string::npos) << problems[0].Message;
    EXPECT_EQ(problems[0].Message.find("Collision"), std::string::npos) << problems[0].Message;

    BrushCookSettings unseen;
    unseen.VisibleInGame = false;
    scene.GetRegistry().Components.AddComponent(sensor, unseen);
    EXPECT_TRUE(SpawnedPrefabProblems(bolt).empty()) << "the advice is enough";
}

TEST_F(SpawnedPrefabChecksTest, ASavedZoneIsCheckedThoughAnotherHasTheFocus)
{
    WorldDocument world(Logging, WorldDocument::UserState::Ignored);
    world.SetContentRoots({ Root });
    world.NewWorld("Range");
    const ZoneId first = world.Manifest().Zones[0].Id;
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetFocusZone(second));
    const EntityId bolt = AuthorBolt(world.FocusDocument().GetScene());
    const EntityId glow = world.FocusDocument().GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs((Root / "worlds/range.sworld").generic_string()));
    const std::string secondSource = world.FocusDocument().SourceAssetPath();
    ASSERT_FALSE(secondSource.empty());
    ASSERT_TRUE(world.SetFocusZone(first));

    SpawnedPrefabChecks checks;
    const std::string saved[] = { secondSource };
    checks.CheckSaved(world, saved);
    EXPECT_EQ(checks.Problems(world.FocusDocument(), {}).size(), 1u) << "the zone saved, not the one in focus";

    ASSERT_TRUE(world.SetFocusZone(second));
    ASSERT_TRUE(world.FocusDocument().GetScene().SetParent(glow, bolt));
    ASSERT_TRUE(world.SaveWorld());
    ASSERT_TRUE(world.SetFocusZone(first));
    checks.CheckSaved(world, saved);
    EXPECT_TRUE(checks.Problems(world.FocusDocument(), {}).empty()) << "fixed and saved";
}

TEST_F(SpawnedPrefabChecksTest, FixingAndSavingAnOpenPrefabClearsItsProblem)
{
    EditorDocument authored(Logging);
    SaveBolt(authored, "prefabs/bolt.sscene");
    WorldDocument open(Logging, WorldDocument::UserState::Ignored);
    open.SetContentRoots({ Root });
    ASSERT_TRUE(open.Load((Root / "prefabs/bolt.sscene").generic_string()));
    SpawnedPrefabChecks checks;
    open.OnSourcesSaved = [&](std::span<const std::string> saved) { checks.CheckSaved(open, saved); };
    checks.Check(open.FocusDocument());
    ASSERT_EQ(checks.Problems(open.FocusDocument(), {}).size(), 1u);

    EditorScene& scene = open.FocusDocument().GetScene();
    std::vector<EntityId> tops;
    for (const EntityId entity : scene.GetRegistry().Components.GetAliveEntities())
        if (!scene.GetParent(entity).IsValid())
            tops.push_back(entity);
    ASSERT_EQ(tops.size(), 2u);
    const bool boltFirst = scene.GetRegistry().Components.HasComponent<Projectile>(tops[0]);
    ASSERT_TRUE(scene.SetParent(tops[boltFirst ? 1 : 0], tops[boltFirst ? 0 : 1]));
    ASSERT_TRUE(open.Save());
    EXPECT_TRUE(checks.Problems(open.FocusDocument(), {}).empty());
}

TEST_F(SpawnedPrefabChecksTest, ADeletedOrRenamedPrefabIsLetGo)
{
    EditorDocument bolt(Logging);
    SaveBolt(bolt, "prefabs/bolt.sscene");
    EditorDocument shot(Logging);
    SaveBolt(shot, "prefabs/shot.sscene");
    SpawnedPrefabChecks checks;
    checks.Check(bolt);
    checks.Check(shot);
    ASSERT_EQ(checks.Problems(bolt, {}).size(), 2u);

    fs::remove(Root / "prefabs/bolt.sscene");
    fs::rename(Root / "prefabs/shot.sscene", Root / "prefabs/renamed.sscene");
    EditorDocument level(Logging);
    level.SetContentRoots({ Root });
    ASSERT_TRUE(level.SaveAs((Root / "prefabs/clean.sscene").generic_string()));
    checks.Check(level);
    EXPECT_TRUE(checks.Problems(level, {}).empty());
}

TEST_F(SpawnedPrefabChecksTest, OnlyTheFocusLocatesItsProblems)
{
    EditorDocument bolt(Logging);
    SaveBolt(bolt, "prefabs/bolt.sscene");
    EditorDocument other(Logging);
    other.SetContentRoots({ Root });
    ASSERT_TRUE(other.SaveAs((Root / "prefabs/other.sscene").generic_string()));
    SpawnedPrefabChecks checks;
    checks.Check(bolt);

    const DocumentRef focusRef{ .Source = nullptr, .Key = "bolt" };
    const std::vector<Problem> focused = checks.Problems(bolt, focusRef);
    ASSERT_EQ(focused.size(), 1u);
    EXPECT_EQ(focused[0].Document, focusRef);
    EXPECT_FALSE(focused[0].Location.empty());

    const std::vector<Problem> elsewhere = checks.Problems(other, {});
    ASSERT_EQ(elsewhere.size(), 1u);
    EXPECT_FALSE(elsewhere[0].Document.has_value());
    EXPECT_TRUE(elsewhere[0].Location.empty());
}
