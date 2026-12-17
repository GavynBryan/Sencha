// A level cooked without a world compiles its links as a one-zone world's:
// they validate, give its navigation and bake what crosses them, and the
// cooked level loads into kSceneLevelZone with every link Active.

#include "../physics/LinkCrossingHost.h"

#include "document/DocumentCook.h"
#include "document/DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"

#include <core/assets/AssetRef.h>
#include <core/logging/ILogSink.h>
#include <core/logging/LoggingProvider.h>
#include <math/Angle.h>
#include <movement/LinkTraversal.h>
#include <render/PointLightComponent.h>
#include <render/extract/LightImageExtraction.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/build/EntityBuildPackage.h>
#include <world/relocation/RelocationSerial.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingRefusal.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldLinkValidation.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZoneId.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

constexpr LinkId kDoor{ 0xe1 };

class ErrorAndWarningLog final : public ILogSink
{
public:
    void Write(LogLevel level, std::string_view, std::string_view message) override
    {
        if (level == LogLevel::Warning || level == LogLevel::Error)
            Messages.emplace_back(message);
    }

    [[nodiscard]] std::size_t Count(std::string_view rule) const
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            Messages, [&](const std::string& message) { return message.find(rule) != std::string::npos; }));
    }

    std::vector<std::string> Messages;
};

class StandaloneLevelLinkCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path() / ("sencha_standalone_link_cook_" + std::to_string(std::random_device{}()));
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc) << "{}";
        Level.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        Level.GetScene().CreateBrush(Vec3d{ 0, -0.5f, 0 }, Vec3d{ 4, 0.5f, 4 });
        Level.GetScene().CreateBrush(Vec3d{ 36, -0.5f, 0 }, Vec3d{ 4, 0.5f, 4 });
    }

    void TearDown() override
    {
        std::error_code ignored;
        fs::remove_all(Root, ignored);
    }

    EditorScene& Scene() { return Level.GetScene(); }

    PersistentEntityId AddAperture(Vec3d at, float yawDegrees)
    {
        const EntityId entity = Scene().CreateEntity(at);
        World& components = Scene().GetRegistry().Components;
        components.TryGet<LocalTransform>(entity)->Value.Rotation =
            Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees));
        components.AddComponent(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } });
        Scene().RefreshDerivedTransforms();
        return Scene().PersistentIdOf(entity);
    }

    void AddLink(const WorldLink& link)
    {
        Scene().GetRegistry().Components.AddComponent(Scene().CreateEntity(Vec3d::Zero()), link);
    }

    // The room door of the crossing tests' door world, and the hall door 40 m on, turned to face -X.
    void AddDoor(bool carriesLiveLight = false)
    {
        const PersistentEntityId room = AddAperture({ 0, 1, 0 }, 0.0f);
        const PersistentEntityId hall = AddAperture({ 40, 1, 0 }, 90.0f);
        WorldLink door = LinkCrossingTest::LinkBetween(kDoor, kSceneLevelZone, room, kSceneLevelZone, hall);
        door.CarriesLiveLight = carriesLiveLight;
        AddLink(door);
    }

    // The door cooked, read back as the runtime reads a cooked level, and imported into kSceneLevelZone.
    void ImportCookedDoor(LinkCrossingTest::LinkCrossingHost& host, bool carriesLiveLight = false)
    {
        AddDoor(carriesLiveLight);
        const DocumentCookResult cooked = CookDocument(Save(), Root, 16.0);
        ASSERT_TRUE(cooked.Success) << cooked.Error;

        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(nullptr, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        SmapContents contents;
        SmapError error;
        ASSERT_TRUE(ReadSmapFile(cooked.CookedScenePath, serializers, contents, &error)) << error.Message;
        // The cell meshes the cook generated need an asset system to decode; the links do not.
        std::erase_if(contents.Entities, [](const SmapEntityRecord& record) { return !record.Persistent.IsValid(); });
        for (const SmapEntityRecord& record : contents.Entities)
            ASSERT_EQ(record.Parent, UINT32_MAX);
        EntityBuildPackage package;
        ASSERT_TRUE(BuildEntityPackageFromSmap(contents, serializers, package, &error)) << error.Message;
        host.Import(kSceneLevelZone, package, serializers);
    }

    fs::path Save()
    {
        const fs::path path = Root / "levels/door.sscene";
        fs::create_directories(path.parent_path());
        EXPECT_TRUE(Level.SaveAs(path.generic_string()));
        return path;
    }

    static std::string Bytes(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }

    fs::path Root;
    LoggingProvider Logging;
    EditorDocument Level{ Logging };
};

TEST_F(StandaloneLevelLinkCookTest, ALinkCompilesAsAOneZoneWorld)
{
    AddDoor();
    std::vector<AuthoredDockCookInput> docks;
    std::vector<AuthoredLinkCookInput> links;
    ASSERT_TRUE(CollectAuthoredTopology(Level, docks, links));
    WorldPartitionManifest level;
    level.Zones.push_back(ZoneHeader{ .Id = kSceneLevelZone, .Name = "door" });
    std::size_t occluderReads = 0;
    const LinkCookZone zone{ .Document = &Level, .Occluders = [&] {
                                ++occluderReads;
                                return std::span<const BakeTriangle>{};
                            } };
    std::string error;
    const std::optional<CookedLinks> cooked =
        CookAuthoredLinks(level, Level, {}, links, { &zone, 1 }, 16.0f, Logging, &error);
    ASSERT_TRUE(cooked.has_value()) << error;
    EXPECT_EQ(cooked->Manifest.Zones.front().Links.size(), 2u) << "both ends are in the one zone";
    EXPECT_EQ(cooked->NavLinks.front().size(), 2u) << "one navigation link each way";
    EXPECT_EQ(cooked->Halos.front().size(), 2u) << "light carried each way";
    EXPECT_EQ(occluderReads, 1u);

    std::string inputError;
    const std::optional<DocumentCookInput> input =
        CollectLevelCookInput(Level, Root, 16.0, Logging, nullptr, {}, {}, &inputError);
    ASSERT_TRUE(input.has_value()) << inputError;
    EXPECT_EQ(input->Snapshot().WorldLinkNavLinks.size(), 2u);
}

TEST_F(StandaloneLevelLinkCookTest, ALinkWithoutItsEndsFailsTheCook)
{
    AddAperture({ 0, 1, 0 }, 0.0f);
    AddAperture({ 40, 1, 0 }, 90.0f);
    WorldLink unpicked;
    unpicked.Id = kDoor;
    AddLink(unpicked);
    const DocumentCookResult result = CookDocument(Save(), Root, 16.0);
    EXPECT_FALSE(result.Success);
    EXPECT_NE(result.Error.find("link"), std::string::npos) << result.Error;
}

TEST_F(StandaloneLevelLinkCookTest, ALinkToAMissingApertureFailsTheCook)
{
    const PersistentEntityId room = AddAperture({ 0, 1, 0 }, 0.0f);
    AddLink(LinkCrossingTest::LinkBetween(kDoor, kSceneLevelZone, room, kSceneLevelZone, PersistentEntityId{ 0x777 }));
    const DocumentCookResult result = CookDocument(Save(), Root, 16.0);
    EXPECT_FALSE(result.Success);
    EXPECT_NE(result.Error.find("CookDocument: partition.link"), std::string::npos) << result.Error;
}

// A world's zone recooked on its own holds apertures whose links live in the
// world scene, so it has nothing to say about them.
TEST_F(StandaloneLevelLinkCookTest, ALevelHoldingOnlyAperturesCooksWithoutJudgingThem)
{
    AddAperture({ 0, 1, 0 }, 0.0f);
    AddAperture({ 40, 1, 0 }, 90.0f);
    ErrorAndWarningLog& log = Logging.AddSink<ErrorAndWarningLog>();
    const DocumentCookResult result = CookDocument(Save(), Root, 16.0, &Logging);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(log.Count(LinkRule::ApertureUnlinked), 0u);
}

TEST_F(StandaloneLevelLinkCookTest, ALevelWithALinkStillWarnsOfAnUnlinkedAperture)
{
    AddDoor();
    AddAperture({ 20, 1, 0 }, 0.0f);
    ErrorAndWarningLog& log = Logging.AddSink<ErrorAndWarningLog>();
    const DocumentCookResult result = CookDocument(Save(), Root, 16.0, &Logging);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(log.Count(LinkRule::ApertureUnlinked), 1u);
}

// A world scene opened or cooked as a plain level names zones it does not have:
// the cook says so and says where its links belong.
TEST_F(StandaloneLevelLinkCookTest, AWorldScenesLinksFailTheCookNamingTheWorldToOpenInstead)
{
    const fs::path scene = Root / "levels/portal_demo_world.sscene";
    fs::create_directories(scene.parent_path());
    fs::copy_file(fs::path(SENCHA_REPO_ROOT) / "templates/fps/assets/levels/portal_demo_world.sscene", scene);
    const DocumentCookResult result = CookDocument(scene, Root, 16.0);
    EXPECT_FALSE(result.Success);
    EXPECT_NE(result.Error.find(LinkRule::ZoneUnknown), std::string::npos) << result.Error;
    EXPECT_NE(result.Error.find(".sworld"), std::string::npos) << result.Error;
}

// A level with no link cooks as it did before levels could hold one, and so
// does one holding only apertures: the same bytes under the same content hash.
TEST_F(StandaloneLevelLinkCookTest, ALevelWithoutLinksCooksAsBefore)
{
    for (const bool apertures : { false, true })
    {
        if (apertures)
            AddAperture({ 0, 1, 0 }, 0.0f);
        const fs::path path = Save();
        const DocumentCookOptions rebuild{ .ForceRebuild = true };
        const DocumentCookResult level = CookDocument(path, Root, 16.0, &Logging, nullptr, {}, rebuild);
        ASSERT_TRUE(level.Success) << level.Error;
        const std::string levelBytes = Bytes(level.CookedScenePath);

        EditorDocument loaded(Logging);
        ASSERT_TRUE(LoadDocumentForCook(loaded, path, Root, nullptr));
        std::optional<DocumentCookInput> direct =
            CollectDocumentCookInput(loaded, Root, 16.0, Logging, nullptr, {}, {}, rebuild);
        ASSERT_TRUE(direct.has_value());
        const DocumentCookResult before =
            ExecuteDocumentCook(std::move(*direct), "door", "levels/door.sscene", Root, Logging);
        ASSERT_TRUE(before.Success) << before.Error;
        EXPECT_EQ(level.ContentHash, before.ContentHash) << "apertures " << apertures;
        EXPECT_EQ(level.CookedScenePath, before.CookedScenePath);
        EXPECT_EQ(levelBytes, Bytes(before.CookedScenePath)) << "apertures " << apertures;
    }
}

// The cooked level as LoadScene stages it: read, packaged and imported into
// kSceneLevelZone with full participation. Its link resolves Active, and a
// character of the level walks through it without leaving the level's zone.
TEST_F(StandaloneLevelLinkCookTest, TheCookedLevelsLinkIsActiveAndCrossed)
{
    LinkCrossingTest::LinkCrossingHost host;
    (void)LinkCrossingTest::AddStaticBox(host.Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, 0.0f));
    (void)LinkCrossingTest::AddStaticBox(host.Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(36.0f, -0.5f, 0.0f));
    ImportCookedDoor(host);
    ASSERT_FALSE(HasFatalFailure());
    host.Resolve();
    const ResolvedLinks& resolved = host.Runtime.Entities().GetResource<ResolvedLinks>();
    ASSERT_EQ(resolved.Active().size(), 1u);
    const ResolvedLink* door = resolved.Find(kDoor);
    ASSERT_NE(door, nullptr);
    EXPECT_EQ(door->ZoneA, kSceneLevelZone);
    EXPECT_EQ(door->ZoneB, kSceneLevelZone);
    EXPECT_FALSE(door->CarriesLiveLight) << "authored without it";
    const Quatf turn = door->AToB.Rotation;

    const StoragePartitionId levelPartition = host.PartitionOf(kSceneLevelZone);
    host.Movers.RecordSweeps(true);
    const EntityId walker = host.Character(Vec3d{ 0, 1.0f, -2 }, levelPartition);
    const Vec3d forward(0.0f, -2.0f, 3.0f);
    for (int tick = 0; tick < 120; ++tick)
    {
        const bool crossed = RelocationSerialOf(host.Runtime.Entities(), walker) > 0;
        host.Tick(walker, crossed ? turn.RotateVector(forward) : forward);
    }
    EXPECT_EQ(RelocationSerialOf(host.Runtime.Entities(), walker), 1u);
    EXPECT_EQ(host.Runtime.Entities().GetEntityPartition(walker), levelPartition);
    EXPECT_GT(host.Centre(walker).X, 30.0f) << "out of the hall door";
    const LinkTraversalStats& stats = EnsureLinkCrossings(host.Runtime.Entities()).Stats;
    EXPECT_EQ(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::BoundToZone)], 0u);
}

// The link entity of a cooked level carries whether it was authored to carry live light, and the id the level was
// authored with, which is what keeps the cook's baked light flagged baked on the images it makes
// (docs/renderer/linked-lights.md, "Baked lights").
TEST_F(StandaloneLevelLinkCookTest, TheCookedLevelsLinkCarriesLiveLightAsAuthoredAndKeepsALightBaked)
{
    LinkCrossingTest::LinkCrossingHost host;
    ImportCookedDoor(host, true);
    ASSERT_FALSE(HasFatalFailure());
    host.Resolve();
    World& world = host.Runtime.Entities();
    const ResolvedLink* door = world.GetResource<ResolvedLinks>().Find(kDoor);
    ASSERT_NE(door, nullptr);
    EXPECT_TRUE(door->CarriesLiveLight) << "the cook carried the authored choice";
    ASSERT_TRUE(world.IsRegistered<PersistentIdComponent>());
    ASSERT_NE(world.TryGet<PersistentIdComponent>(door->Link), nullptr) << "the cook gave the link an id";
    EXPECT_TRUE(HasAuthoredPersistentId(world, door->Link));

    const StoragePartitionId levelPartition = host.PartitionOf(kSceneLevelZone);
    const EntityId light = world.CreateEntity(levelPartition);
    WorldTransform at{};
    at.Value.Position = door->FrameA.Origin + door->FrameA.Normal * 3.0f;
    world.AddComponent(light, at);
    PointLightComponent point{};
    point.BakeContribution = LightBakeContribution::Direct;
    world.AddComponent(light, point);

    StoragePartitionSet visible;
    visible.Add(levelPartition);
    LightImageExtraction extraction;
    const std::span<const LightImageCandidate> images =
        extraction.Gather(world, visible, world.GetResource<ResolvedLinks>().Active());
    ASSERT_EQ(images.size(), 1u);
    EXPECT_NE(images[0].Image.Light.Type & kGpuLightBakedBit, 0u);
}
} // namespace
