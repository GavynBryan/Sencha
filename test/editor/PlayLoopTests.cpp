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
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRecord.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleTypes.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>
#include <projectile/Projectile.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>
#include <render/PointLightComponent.h>

#include "../support/CookedContent.h"
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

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

    // A play with its cook run on `Workers` worker threads, none being the
    // serial reference.
    template <std::uint32_t Workers>
    class PlayRig : public ::testing::Test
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
            Cook.SetSaveGate([this](std::string& error) { return Sources.SaveChanged(error); });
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

        std::size_t Drained = 0; // what the workers finished, as WaitFor took it in

        // Until `done`, draining what the workers finished, or a minute.
        template <typename Done>
        void WaitFor(Done done)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(1);
            while (!done() && std::chrono::steady_clock::now() < deadline)
            {
                Drained += Tasks.DrainCompletions();
                std::this_thread::yield();
            }
            ASSERT_TRUE(done()) << "timed out";
        }

        void Pump()
        {
            if (Workers > 0)
                return WaitFor([this] { return !Cook.IsActive(); });
            while (Tasks.PumpWork() + Tasks.DrainCompletions() > 0)
            {
            }
        }

        // Each scene the cook collects, by file, in the order it does.
        std::vector<std::string> Collected;
        void RecordCollected(CookSession& cook)
        {
            cook.SetSceneObserver([this](const EditorDocument& scene) {
                Collected.push_back(fs::relative(fs::path(std::string(scene.GetDisplayName())), AssetsDir()).generic_string());
            });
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
        AsyncTaskQueue Tasks{ Workers };
        RuntimeAssets Assets{ Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{} };
        WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
        ProjectDescriptor Project;
        CookSession Cook{ Logging, Tasks, World, &Project, &Assets };

        std::vector<std::string> Log;
        DocumentSourceSet Sources;
        FakeDocumentSource Documents{ "documents", Sources, Log };
        std::vector<PlayTarget> Launched;
        std::vector<PlayTopology> Topologies;
        PlayHost Host{ .CanLaunch = [](std::string&) { return true; },
                       .Launch = [this](const PlayTarget& target, PlayTopology topology, std::string&) {
                           Launched.push_back(target);
                           Topologies.push_back(topology);
                           return true;
                       } };
        PlayLoop Loop{ Logging, Cook, World, &Project, Host };
    };
    using PlayLoopTest = PlayRig<0>;
    using PlayLoopWorkerTest = PlayRig<2>;

#ifndef _WIN32
    // Holds a worker inside the cook: the cook index, which only a worker
    // reads, is a pipe nothing is written to until the hold is let go.
    class WorkerHold
    {
    public:
        explicit WorkerHold(const fs::path& assets) : Index((assets / ".cooked/index.json").string())
        {
            fs::create_directories(assets / ".cooked");
            EXPECT_EQ(::mkfifo(Index.c_str(), 0600), 0);
        }
        ~WorkerHold() { LetGo(); }
        WorkerHold(const WorkerHold&) = delete;
        WorkerHold& operator=(const WorkerHold&) = delete;

        // Whether a worker is in the cook: a pipe opens for writing only once
        // something reads it.
        [[nodiscard]] bool Caught()
        {
            if (Writer < 0)
                Writer = ::open(Index.c_str(), O_WRONLY | O_NONBLOCK);
            return Writer >= 0;
        }

        void LetGo()
        {
            if (Index.empty())
                return;
            const int both = ::open(Index.c_str(), O_RDWR | O_NONBLOCK);
            ::unlink(Index.c_str());
            for (const int end : { both, Writer })
                if (end >= 0)
                    ::close(end);
            Index.clear();
        }

    private:
        std::string Index;
        int Writer = -1;
    };
#endif

    // What a scene source that will not load says about itself.
    std::string LoadError(LoggingProvider& logging, std::string_view text)
    {
        EditorDocument document(logging);
        std::string error;
        EXPECT_FALSE(document.LoadFromSceneText(text, &error));
        return error;
    }

    constexpr std::string_view kNotAScene = "{ this is not a scene";
    constexpr std::string_view kNoIdentity = "{ format_version: 3, entities: [ { components: {} } ] }";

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

TEST_F(PlayLoopTest, AProfilesIdIsLookedForBeforeAnothersName)
{
    AuthorScene("levels/range.sscene", 5.0f);
    Open("levels/range.sscene");
    CookProfile named = BuiltInCookProfiles().front();
    named.Id = "first";
    named.Name = "release";
    CookProfile identified = named;
    identified.Id = "release";
    identified.Name = "Second";
    Project.CookProfiles = { named, identified };
    ASSERT_TRUE(Cook.StartById("release", false)) << Cook.GetStatus().LastError;
    Pump();
    ASSERT_NE(Cook.LastRecord(), nullptr) << Cook.GetStatus().LastError;
    EXPECT_EQ(Cook.LastRecord()->ProfileId, "release");
}

TEST_F(PlayLoopTest, TheCookCommandUsesTheProjectsDefaultProfile)
{
    AuthorScene("levels/range.sscene", 5.0f);
    Open("levels/range.sscene");
    Project.DefaultCookProfile = "no_lighting";
    Cook.RegisterCommands(Console, "test");
    ConsoleExecutionContext context{ .Registry = Console };
    ASSERT_TRUE(Console.FindCommand("cook")->Callback(context, {}).Succeeded());
    Pump();
    ASSERT_NE(Cook.LastRecord(), nullptr) << Cook.GetStatus().LastError;
    EXPECT_EQ(Cook.LastRecord()->ProfileId, "no_lighting");
}

// Nothing is cooked for it, and the game looks for no file that is not listed.
TEST_F(PlayLoopTest, AFileAddedByHandIsFoundByTheNextGame)
{
    const fs::path sharedRoot = Dir / "shared";
    fs::create_directories(sharedRoot);
    Project.ContentRoots.push_back(sharedRoot.string());
    AuthorScene("levels/range.sscene", 5.0f);
    Open("levels/range.sscene");
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    Write("materials/brick.smat", R"({"version": 2})");
    std::ofstream(sharedRoot / "stone.smat") << R"({"version": 2})";
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 2u) << StoppedMessage();
    EXPECT_TRUE(MountedByAGame(AssetsDir(), Logging).Contains("asset://materials/brick.smat"));
    EXPECT_TRUE(MountedByAGame(sharedRoot, Logging).Contains("asset://stone.smat")) << "no scene is cooked into it";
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

TEST_F(PlayLoopTest, EveryFailingSceneContentNamesStopsPlayWithTheCooksOwnReason)
{
    AuthorScene("levels/range.sscene", 5.0f);
    Write("prefabs/broken.sscene", kNotAScene);
    Write("effects/nameless.sscene", kNoIdentity);
    Write("abilities/bolt.sdata", R"({ "type": "authored.bindings", "version": 1, "data": { "bindings": [
        { "key": "fire", "verb": "test.fire", "arguments": { "projectile": { "asset": "asset://prefabs/broken.smap" } } },
        { "key": "aim", "verb": "test.aim", "arguments": { "projectile": { "asset": "asset://effects/nameless.smap" } } }
        ] } })");
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    EXPECT_TRUE(Launched.empty());
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Error);
    EXPECT_NE(StoppedMessage().find("prefabs/broken.sscene"), std::string::npos) << StoppedMessage();
    EXPECT_NE(StoppedMessage().find("effects/nameless.sscene"), std::string::npos) << StoppedMessage();

    const std::span<const Problem> failures = Loop.SceneFailures();
    ASSERT_EQ(failures.size(), 2u);
    for (const Problem& failure : failures)
        EXPECT_EQ(failure.Severity, ProblemSeverity::Error) << failure.Message;
    EXPECT_NE(failures[0].Message.find(LoadError(Logging, kNoIdentity)), std::string::npos) << failures[0].Message;
    EXPECT_NE(failures[1].Message.find(LoadError(Logging, kNotAScene)), std::string::npos) << failures[1].Message;
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/levels/range.smap")) << "the rest of the run still cooked";
}

TEST_F(PlayLoopTest, AFailingPrefabNothingNamesIsAWarningAndPlayGoesOn)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/a_lamp.sscene", 7.0f);
    Write("prefabs/broken.sscene", kNotAScene);
    Write("prefabs/nameless.sscene", kNoIdentity);
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_FALSE(Loop.Stopped().has_value()) << StoppedMessage();
    const std::span<const Problem> failures = Loop.SceneFailures();
    ASSERT_EQ(failures.size(), 2u);
    EXPECT_EQ(failures[0].Severity, ProblemSeverity::Warning);
    EXPECT_EQ(failures[1].Severity, ProblemSeverity::Warning);
    EXPECT_NE(failures[0].Message.find("'prefabs/broken.sscene'"), std::string::npos) << failures[0].Message;
    EXPECT_NE(failures[0].Message.find(LoadError(Logging, kNotAScene)), std::string::npos) << failures[0].Message;
    EXPECT_NE(failures[1].Message.find(LoadError(Logging, kNoIdentity)), std::string::npos) << failures[1].Message;
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/prefabs/a_lamp.smap"));
    EXPECT_EQ(Loop.TransportFacet(false).State, TransportState::Idle);
}

TEST_F(PlayLoopTest, APlayThatLaunchedPastAFailingPrefabNeverShowsFailed)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("levels/other.sscene", 6.0f);
    Write("prefabs/broken.sscene", kNotAScene);
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();

    Open("levels/other.sscene");
    Loop.Update();
    EXPECT_TRUE(Loop.SceneFailures().empty()) << "the author moved on";
    EXPECT_EQ(Loop.TransportFacet(false).State, TransportState::Idle);

    EXPECT_FALSE(Cook.StartById("no such profile"));
    EXPECT_EQ(Loop.TransportFacet(false).State, TransportState::Failed) << "a later cook's failure is its own";
}

TEST_F(PlayLoopTest, ALevelThatFailsToCookStopsPlay)
{
    Write("levels/broken.sscene", kNotAScene);

    EXPECT_FALSE(Play("levels/broken")) << "the one unit failed before the cook could start another";
    Pump();
    EXPECT_TRUE(Launched.empty());
    EXPECT_NE(StoppedMessage().find("levels/broken.sscene"), std::string::npos) << StoppedMessage();
    ASSERT_EQ(Loop.SceneFailures().size(), 1u);
    EXPECT_EQ(Loop.SceneFailures()[0].Severity, ProblemSeverity::Error);
    EXPECT_EQ(Loop.TransportFacet(false).State, TransportState::Failed);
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
    const WorkspaceTransportFacet transport = Loop.TransportFacet(false);
    EXPECT_EQ(transport.State, TransportState::Idle) << "a cancel is the author's own act, not a failure";
    EXPECT_EQ(transport.Readout, StoppedMessage());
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
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/worlds/range.swmap"));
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

TEST_F(PlayLoopTest, PublishedAcousticsSayWhichRevisionOfTheOpenLevelTheyCameFrom)
{
    AuthorScene("levels/hall.sscene", 7.0f);
    Open("levels/hall.sscene");
    World.FocusDocument().MarkDirty();
    ASSERT_TRUE(World.FocusDocument().Save());
    ASSERT_TRUE(Cook.StartById("full"));
    Pump();
    ASSERT_TRUE(Cook.FocusPublication().has_value());
    EXPECT_EQ(Cook.FocusPublication()->AcousticsRevision, World.FocusDocument().Revision());

    World.FocusDocument().MarkDirty();
    ASSERT_TRUE(World.FocusDocument().Save());
    EXPECT_NE(Cook.FocusPublication()->AcousticsRevision, World.FocusDocument().Revision());

    Open("levels/hall.sscene");
    EXPECT_TRUE(Cook.FocusPublication()->ThisSession);
    EXPECT_FALSE(Cook.FocusPublication()->AcousticsRevision.has_value()) << "read again, so not what that cook read";
}

TEST_F(PlayLoopTest, ACookThatKeepsTheAcousticsDoesNotCallThemNew)
{
    AuthorScene("levels/hall.sscene", 7.0f);
    Open("levels/hall.sscene");
    ASSERT_TRUE(Cook.StartById("full"));
    Pump();
    const std::uint64_t baked = World.FocusDocument().Revision();
    World.FocusDocument().MarkDirty();
    ASSERT_TRUE(World.FocusDocument().Save());
    ASSERT_NE(World.FocusDocument().Revision(), baked);

    ASSERT_TRUE(Cook.StartById("lighting_only"));
    Pump();
    ASSERT_TRUE(Cook.FocusPublication().has_value());
    EXPECT_EQ(Cook.FocusPublication()->AcousticsRevision, baked);
}

TEST_F(PlayLoopTest, AWorldsPublishedAcousticsSayWhichRevisionOfTheOpenZoneTheyCameFrom)
{
    Write("materials/dev/gray.smat", "{}");
    World.NewWorld("Range");
    World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    World.FocusDocument().MarkDirty();
    const fs::path worldFile = AssetsDir() / "worlds/range.sworld";
    fs::create_directories(worldFile.parent_path());
    ASSERT_TRUE(World.SaveWorldAs(worldFile.generic_string()));
    ASSERT_TRUE(Cook.StartById("full"));
    Pump();
    ASSERT_TRUE(Cook.FocusPublication().has_value());
    EXPECT_EQ(Cook.FocusPublication()->AcousticsRevision, World.FocusDocument().Revision());
}

TEST_F(PlayLoopTest, ACookedWorldIsServedByTheRunningEditorAsItWasLastCooked)
{
    Write("materials/dev/gray.smat", "{}");
    World.NewWorld("Range");
    World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    fs::create_directories(AssetsDir() / "worlds");
    ASSERT_TRUE(World.SaveWorldAs((AssetsDir() / "worlds/range.sworld").generic_string()));

    const auto playAndReadZoneCount = [&]() -> std::size_t {
        EXPECT_TRUE(Play()) << StoppedMessage();
        Pump();
        const AssetRecord* record = Assets.Registry.FindByPath("asset://worlds/range.swmap");
        std::vector<std::byte> bytes;
        std::string why;
        WorldPartitionManifest served;
        if (record == nullptr || !ReadAssetBytes(*record, bytes, why) || !DecodeCookedWorld(bytes, served, nullptr))
            return 0;
        for (const ZoneHeader& zone : served.Zones)
            EXPECT_NE(Assets.Registry.Find(zone.CookedSceneRef), nullptr) << zone.CookedSceneRef.Path;
        return served.Zones.size();
    };
    EXPECT_EQ(playAndReadZoneCount(), 1u);

    (void)World.AddZone(World.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(World.SaveWorld());
    EXPECT_EQ(playAndReadZoneCount(), 2u);
}

TEST_F(PlayLoopTest, AWorldOpenInTheEditorIsCookedAsItIsHeldNotReadAgain)
{
    Write("materials/dev/gray.smat", "{}");
    World.NewWorld("Range");
    World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const fs::path worldFile = AssetsDir() / "worlds/range.sworld";
    fs::create_directories(worldFile.parent_path());
    ASSERT_TRUE(World.SaveWorldAs(worldFile.generic_string()));
    // Unreadable from here on, unchanged: only the world held open can be cooked.
    fs::permissions(worldFile, fs::perms::none);

    const bool played = Play();
    Pump();
    fs::permissions(worldFile, fs::perms::owner_read | fs::perms::owner_write);
    ASSERT_TRUE(played) << StoppedMessage();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_TRUE(fs::exists(AssetsDir() / ".cooked/worlds/range.swmap"));
}

TEST_F(PlayLoopTest, AScenePlacedAsAZoneIsCookedByItsWorldAlone)
{
    Write("materials/dev/gray.smat", "{}");
    World.NewWorld("Range");
    World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const fs::path worldFile = AssetsDir() / "worlds/range.sworld";
    fs::create_directories(worldFile.parent_path());
    ASSERT_TRUE(World.SaveWorldAs(worldFile.generic_string()));
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    const fs::path zone = fs::relative(World.ResolveScenePath(World.Manifest().Zones[0].SceneRef), AssetsDir());
    std::string ability(kBoltAbility);
    ability.replace(ability.find("effects/bolt.smap"), std::string_view("effects/bolt.smap").size(),
                    fs::path(zone).replace_extension(".smap").generic_string());
    Write("abilities/bolt.sdata", ability);
    RecordCollected(Cook);

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_EQ(Collected, (std::vector<std::string>{ "prefabs/lamp.sscene" }))
        << "the ability names the zone's scene, and the world's cook cooks it";
}

TEST_F(PlayLoopTest, AnAbstractPrefabHasNothingToCook)
{
    AuthorScene("levels/range.sscene", 5.0f);
    Write("prefabs/fragments/glow.sscene",
          "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f1', components: {} } ] }");
    Open("levels/range.sscene");

    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    EXPECT_TRUE(Loop.SceneFailures().empty());
    EXPECT_FALSE(fs::exists(AssetsDir() / ".cooked/prefabs/fragments/glow.smap"));
}

TEST_F(PlayLoopTest, APlayAskedForWhileOneWaitsLeavesThatOneAlone)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    Open("levels/range.sscene");
    Loop.RegisterCommands(Console, "test", [] { return std::string("full"); });
    const ConsoleCommandMetadata* play = Console.FindCommand("play");
    ASSERT_NE(play, nullptr);

    ASSERT_TRUE(Play()) << StoppedMessage();
    ASSERT_TRUE(Loop.IsPreparing());
    ConsoleExecutionContext context{ .Registry = Console };
    EXPECT_FALSE(play->Callback(context, {}).Succeeded());
    EXPECT_FALSE(Play("levels/range"));
    EXPECT_TRUE(Loop.IsPreparing());
    EXPECT_FALSE(Loop.Stopped().has_value()) << StoppedMessage();

    Pump();
    ASSERT_EQ(Launched.size(), 1u);
    EXPECT_FALSE(Loop.Stopped().has_value()) << "a play that launched reports nothing: " << StoppedMessage();
}

TEST_F(PlayLoopTest, ASceneSavedWhileTheCookRunsIsCookedAgainBeforeLaunch)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("effects/bolt.sscene", 7.0f);
    Write("abilities/bolt.sdata", kBoltAbility);
    Open("levels/range.sscene");
    RecordCollected(Cook);

    ASSERT_TRUE(Play()) << StoppedMessage();
    ASSERT_EQ(Collected, (std::vector<std::string>{ "effects/bolt.sscene" })) << "the bolt is read as the cook starts";
    AuthorScene("effects/bolt.sscene", 9.0f);
    Pump();
    ASSERT_EQ(Launched.size(), 1u) << StoppedMessage();
    const fs::path cookedBolt = AssetsDir() / ".cooked/effects/bolt.smap";
    const std::string launchedWith = ReadBytes(cookedBolt);

    Collected.clear();
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    ASSERT_EQ(Launched.size(), 2u) << StoppedMessage();
    EXPECT_EQ(ReadBytes(cookedBolt), launchedWith) << "the first launch already had the save";
    EXPECT_EQ(Collected, (std::vector<std::string>{ "effects/bolt.sscene", "levels/range.sscene" }))
        << "with nothing saved meanwhile, the list runs once";
}

TEST_F(PlayLoopWorkerTest, WorkersCookTheSameScenesInTheSameOrderAsTheSerialPath)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    AuthorScene("prefabs/b_lamp.sscene", 8.0f);
    AuthorScene("effects/bolt.sscene", 9.0f);
    Write("abilities/bolt.sdata", kBoltAbility);
    Open("levels/range.sscene");

    std::vector<std::string> serial;
    {
        AsyncTaskQueue serialTasks{ 0 };
        CookSession serialCook{ Logging, serialTasks, World, &Project, &Assets };
        RecordCollected(serialCook);
        PlayLoop serialLoop{ Logging, serialCook, World, &Project, Host };
        ASSERT_TRUE(serialLoop.Play(PlayTopology::Alone, "full")) << StoppedMessage();
        while (serialTasks.PumpWork() + serialTasks.DrainCompletions() > 0)
        {
        }
        serial = std::exchange(Collected, {});
    }
    ASSERT_EQ(serial.size(), 4u);

    RecordCollected(Cook);
    ASSERT_TRUE(Play()) << StoppedMessage();
    Pump();
    EXPECT_EQ(Collected, serial);
    EXPECT_EQ(Launched.size(), 2u);
}

#ifndef _WIN32
TEST_F(PlayLoopWorkerTest, ACancelWhileAWorkerCooksEndsThePlayWithNothingAfterIt)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    AuthorScene("prefabs/m_lamp.sscene", 8.0f);
    Open("levels/range.sscene");
    RecordCollected(Cook);
    WorkerHold hold(AssetsDir());

    ASSERT_TRUE(Play()) << StoppedMessage();
    WaitFor([&] { return hold.Caught(); });
    Cook.Cancel();
    EXPECT_TRUE(Cook.IsActive()) << "a running cook ends at its next step, not at once";
    hold.LetGo();
    Pump();
    EXPECT_TRUE(Launched.empty());
    EXPECT_EQ(Collected.size(), 1u) << "nothing is collected once the cancel is asked for";
    ASSERT_TRUE(Loop.Stopped().has_value());
    EXPECT_EQ(Loop.Stopped()->Severity, ProblemSeverity::Warning);
    EXPECT_NE(StoppedMessage().find("cancelled"), std::string::npos) << StoppedMessage();
}

TEST_F(PlayLoopWorkerTest, AnEditorClosedMidCookLaunchesNothing)
{
    AuthorScene("levels/range.sscene", 5.0f);
    AuthorScene("prefabs/lamp.sscene", 7.0f);
    Open("levels/range.sscene");
    WorkerHold hold(AssetsDir());

    auto cook = std::make_unique<CookSession>(Logging, Tasks, World, &Project, &Assets);
    auto loop = std::make_unique<PlayLoop>(Logging, *cook, World, &Project, Host);
    ASSERT_TRUE(loop->Play(PlayTopology::Alone, "full"));
    WaitFor([&] { return hold.Caught(); });
    loop.reset();
    cook.reset();
    hold.LetGo();

    WaitFor([this] { return Drained > 0; });
    EXPECT_TRUE(Launched.empty()) << "the cook that outlived its session went nowhere";
}
#endif
