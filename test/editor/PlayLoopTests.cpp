// Play saves, brings everything the launched level or world can load up to date
// through the cook session, and launches only when that cook finished. What it
// launches is a level or a world, never a prefab.

#include "FakeDocumentSource.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityNameComponent.h"
#include "document/WorldDocument.h"
#include "project/CookSession.h"
#include "project/PlayLoop.h"
#include "project/Project.h"
#include "workspace/SpawnedPrefabChecks.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>
#include <projectile/Projectile.h>
#include <zone/WorldPartitionIds.h>
#include <render/PointLightComponent.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    std::string ReadBytes(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }

    class PlayLoopTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Dir = fs::temp_directory_path() / ("sencha_playloop_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Dir);
            fs::create_directories(AssetsDir());
            Project.Directory = Dir.string();
            Project.ContentRoots = { AssetsDir().string() };
            World.SetContentRoots({ AssetsDir() });
            World.SetAssetEnvironment(Assets);
        }

        void TearDown() override
        {
            Sources.DiscardAll();
            std::error_code ec;
            fs::remove_all(Dir, ec);
        }

        [[nodiscard]] fs::path AssetsDir() const { return Dir / "assets"; }

        void Write(const std::string& rel, std::string_view contents)
        {
            const fs::path path = AssetsDir() / rel;
            fs::create_directories(path.parent_path());
            std::ofstream(path, std::ios::trunc) << contents;
        }

        // A scene of one light, so each intensity cooks to different bytes.
        fs::path AuthorScene(const std::string& rel, float intensity)
        {
            EditorDocument document(Logging);
            document.SetContentRoots({ AssetsDir() });
            const EntityId light = document.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
            PointLightComponent lamp{};
            lamp.Intensity = intensity;
            document.GetScene().GetRegistry().Components.AddComponent(light, lamp);
            const fs::path path = AssetsDir() / rel;
            fs::create_directories(path.parent_path());
            EXPECT_TRUE(document.SaveAs(path.generic_string()));
            return path;
        }

        void Open(const std::string& rel) { ASSERT_TRUE(World.Load((AssetsDir() / rel).generic_string())); }

        bool Play(std::string_view map = {}, PlayTopology topology = PlayTopology::Alone)
        {
            return Loop.Play(topology, "full", map);
        }

        void Pump()
        {
            while (Tasks.PumpWork() + Tasks.DrainCompletions() > 0)
            {
            }
        }

        [[nodiscard]] std::map<std::string, fs::file_time_type> CookedFiles() const
        {
            std::map<std::string, fs::file_time_type> files;
            for (const fs::directory_entry& entry : fs::recursive_directory_iterator(AssetsDir() / ".cooked"))
                if (entry.is_regular_file())
                    files[entry.path().generic_string()] = entry.last_write_time();
            return files;
        }

        [[nodiscard]] std::string StoppedMessage() const
        {
            return Loop.Stopped() ? Loop.Stopped()->Message : std::string{};
        }

        fs::path Dir;
        LoggingProvider Logging;
        ConsoleRegistry Console;
        AsyncTaskQueue Tasks{ 0 };
        RuntimeAssets Assets{ Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{} };
        WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
        ProjectDescriptor Project;
        CookSession Cook{ Logging, Console, Tasks, World, &Project, &Assets };

        std::vector<std::string> Log;
        DocumentSourceSet Sources;
        FakeDocumentSource Documents{ "documents", Sources, Log };
        std::vector<PlayTarget> Launched;
        std::vector<PlayTopology> Topologies;
        PlayLoop Loop{ Logging, Cook, World, &Project,
                       { .Save = [this](std::string& error) { return Sources.SaveChanged(error); },
                         .CanLaunch = [](std::string&) { return true; },
                         .Launch = [this](const PlayTarget& target, PlayTopology topology, std::string&) {
                             Launched.push_back(target);
                             Topologies.push_back(topology);
                             return true;
                         } } };
    };

    constexpr std::string_view kBoltAbility =
        R"({ "type": "authored.bindings", "version": 1, "data": {
            "bindings": [ { "key": "fire", "verb": "test.fire",
                "arguments": { "projectile": { "asset": "asset://effects/bolt.smap" } } } ] } })";
}

TEST_F(PlayLoopTest, AnEditedSceneNamedOnlyByADataAssetIsRecookedBeforeLaunch)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("effects/bolt.sscene", 7.0f);
    Write("abilities/bolt.sdata", kBoltAbility);
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Launched[0].Level.Name, "levels/range");
    const fs::path cookedBolt = AssetsDir() / ".cooked/effects/bolt.smap";
    ASSERT_TRUE(fs::exists(cookedBolt)) << "the scene the ability names is cooked with the level";
    const std::string before = ReadBytes(cookedBolt);

    AuthorScene("effects/bolt.sscene", 9.0f);
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 2u) << StoppedMessage();
    EXPECT_NE(ReadBytes(cookedBolt), before) << "the edit reaches the cooked scene the game loads";
}

TEST_F(PlayLoopTest, AnUpToDateProjectCooksNothing)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    Open("levels/range.sscene");
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    const auto cooked = CookedFiles();
    ASSERT_TRUE(cooked.contains((AssetsDir() / ".cooked/prefabs/lamp.smap").generic_string()));

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 2u) << StoppedMessage();
    EXPECT_EQ(CookedFiles(), cooked) << "every scene was already up to date, so nothing was written";
}

TEST_F(PlayLoopTest, WithAPrefabOpenPlayLaunchesTheLevelLastOpen)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/bolt.sscene", 7.0f);
    Open("levels/range.sscene");
    Loop.Update();
    Open("prefabs/bolt.sscene");
    Loop.Update();

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Launched[0].Level.Kind, LevelKind::Scene);
    EXPECT_EQ(Launched[0].Level.Name, "levels/range");
}

TEST_F(PlayLoopTest, WithOnlyAPrefabEverOpenPlaySaysSoAndLaunchesNothing)
{
    AuthorScene("prefabs/bolt.sscene", 7.0f);
    Open("prefabs/bolt.sscene");

    EXPECT_FALSE(Play());
    Pump();
    EXPECT_TRUE(Launched.empty());
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Error);
    EXPECT_NE(StoppedMessage().find("'prefabs/bolt' is a prefab"), std::string::npos) << StoppedMessage();
    EXPECT_FALSE(Cook.IsActive());
}

TEST_F(PlayLoopTest, CookingAPrefabLeavesWhatPlayLaunchesAlone)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/bolt.sscene", 7.0f);
    Open("levels/range.sscene");
    Loop.Update();
    Open("prefabs/bolt.sscene");
    Loop.Update();

    ASSERT_TRUE(Cook.StartById("full"));
    Pump();
    ASSERT_TRUE(fs::exists(AssetsDir() / ".cooked/prefabs/bolt.smap"));

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Launched[0].Level.Name, "levels/range");
}

TEST_F(PlayLoopTest, ANamedMapIsBroughtUpToDateAndLaunched)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("levels/yard.sscene", 6.0f);
    Open("levels/range.sscene");

    ASSERT_TRUE(Play("levels/yard", PlayTopology::Hosted)) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Launched[0].Level.Name, "levels/yard");
    EXPECT_EQ(Topologies[0], PlayTopology::Hosted);
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/levels/yard.smap"));

    EXPECT_FALSE(Play("levels/nowhere"));
    EXPECT_EQ(Launched.size(), 1u);
    EXPECT_NE(StoppedMessage().find("no level 'levels/nowhere'"), std::string::npos) << StoppedMessage();
}

TEST_F(PlayLoopTest, ANamedPrefabIsRefused)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/bolt.sscene", 7.0f);
    Open("levels/range.sscene");

    EXPECT_FALSE(Play("prefabs/bolt"));
    Pump();
    EXPECT_TRUE(Launched.empty());
    EXPECT_FALSE(Cook.IsActive());
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Error);
    EXPECT_NE(StoppedMessage().find("'prefabs/bolt' is a prefab"), std::string::npos) << StoppedMessage();
}

TEST_F(PlayLoopTest, ASaveThatFailsOrConflictsLaunchesNothing)
{
    AuthorScene("levels/range.sscene", 5.0f);
    Open("levels/range.sscene");

    for (const DocumentSaveStatus status : { DocumentSaveStatus::Failed, DocumentSaveStatus::Conflict })
    {
        Documents.Edit("level");
        Documents.Documents["level"].SaveAs = status;
        EXPECT_FALSE(Play());
        Pump();
        EXPECT_TRUE(Launched.empty());
        EXPECT_FALSE(fs::exists(AssetsDir() / ".cooked/levels/range.smap")) << "nothing is cooked either";
        EXPECT_NE(StoppedMessage().find("'level'"), std::string::npos) << StoppedMessage();
    }
}

TEST_F(PlayLoopTest, ACookThatFailsLaunchesNothing)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/a_lamp.sscene", 7.0f);
    Write("prefabs/broken.sscene", "{ this is not a scene");
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    EXPECT_TRUE(Launched.empty());
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Error);
    EXPECT_NE(StoppedMessage().find("prefabs/broken.sscene"), std::string::npos) << StoppedMessage();
}

TEST_F(PlayLoopTest, ACancelledCookLaunchesNothing)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    EXPECT_TRUE(Loop.IsPreparing());
    Cook.Cancel();
    Pump();
    EXPECT_TRUE(Launched.empty());
    EXPECT_FALSE(Loop.IsPreparing());
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Warning);
    EXPECT_NE(StoppedMessage().find("cancelled"), std::string::npos) << StoppedMessage();
}

TEST_F(PlayLoopTest, AWorldIsCookedWithWhatItCanLoadAndLaunchedFromItsZone)
{
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    Write("materials/dev/gray.smat", "{}");
    World.NewWorld("Range");
    World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const fs::path worldFile = AssetsDir() / "worlds/range.sworld";
    fs::create_directories(worldFile.parent_path());
    ASSERT_TRUE(World.SaveWorldAs(worldFile.generic_string()));
    const ZoneId zone = World.FocusZone();

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Launched[0].Level.Kind, LevelKind::World);
    EXPECT_EQ(Launched[0].Level.Name, "range");
    EXPECT_EQ(Launched[0].Zone, zone);
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/worlds/range.sworld.json"));
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/prefabs/lamp.smap"));
    EXPECT_EQ(PlayArguments(Launched[0]), (std::vector<std::string>{ "+world", "range", ZoneIdToString(zone) }));
}

TEST_F(PlayLoopTest, AProjectileWithTwoTopEntitiesIsReportedWhenPlayCooksIt)
{
    AuthorScene("levels/range.sscene", 5.0f);
    {
        EditorDocument bolt(Logging);
        bolt.SetContentRoots({ AssetsDir() });
        EditorScene& scene = bolt.GetScene();
        const EntityId body = scene.CreateEntity(Vec3d{ 0, 0, 0 });
        scene.SetComponent(body, EntityNameComponent{ InlineString<64>("Bolt") });
        scene.GetRegistry().Components.AddComponent(body, Projectile{});
        const EntityId glow = scene.CreateEntity(Vec3d{ 0, 0, 0 });
        scene.SetComponent(glow, EntityNameComponent{ InlineString<64>("Glow") });
        fs::create_directories(AssetsDir() / "prefabs");
        ASSERT_TRUE(bolt.SaveAs((AssetsDir() / "prefabs/bolt.sscene").generic_string()));

        const std::vector<Problem> problems = SpawnedPrefabProblems(bolt);
        ASSERT_EQ(problems.size(), 1u);
        EXPECT_NE(problems[0].Message.find("Prefab 'bolt'"), std::string::npos) << problems[0].Message;
        EXPECT_NE(problems[0].Message.find("'Glow' stands beside 'Bolt'"), std::string::npos) << problems[0].Message;
        EXPECT_NE(problems[0].Message.find("Projectile"), std::string::npos) << problems[0].Message;

        ASSERT_TRUE(scene.SetParent(glow, body));
        EXPECT_TRUE(SpawnedPrefabProblems(bolt).empty()) << "one root with the glow under it spawns";
    }

    SpawnedPrefabChecks checks;
    Cook.SetSceneObserver([&checks](const EditorDocument& scene) { checks.Check(scene); });
    Open("levels/range.sscene");
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    const std::vector<Problem> reported = checks.Problems(World.FocusDocument(), {});
    ASSERT_EQ(reported.size(), 1u);
    EXPECT_NE(reported[0].Message.find("'Glow'"), std::string::npos) << reported[0].Message;
    EXPECT_FALSE(reported[0].Document.has_value()) << "the prefab is not the document open";
}

TEST_F(PlayLoopTest, ALevelIsNeverHeldToTheSpawnedPrefabRule)
{
    EditorDocument level(Logging);
    level.SetContentRoots({ AssetsDir() });
    const EntityId shot = level.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    level.GetScene().GetRegistry().Components.AddComponent(shot, Projectile{});
    (void)level.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    fs::create_directories(AssetsDir() / "levels");
    ASSERT_TRUE(level.SaveAs((AssetsDir() / "levels/range.sscene").generic_string()));
    EXPECT_TRUE(SpawnedPrefabProblems(level).empty());
}
