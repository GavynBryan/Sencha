#include "PublishedHall.h"
#include "document/BrushComponents.h"
#include "document/EditorDocument.h"
#include "document/PlacedAcousticVolumes.h"
#include "project/PublishedAcoustics.h"

#include <assets/cook/CookDiagnostic.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/registry/Registry.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace
{
class PublishedAcousticsTest : public ::testing::Test, protected PublishedHall
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    // The state once whatever `Show` asked for has been read.
    PublishedAcousticsState ShowAndRead(const std::optional<CookSession::Publication>& published, std::uint64_t serial = 1)
    {
        Acoustics.Show(published, serial, Level);
        Tasks.PumpWork();
        Tasks.DrainCompletions();
        Acoustics.Show(published, serial, Level);
        return Acoustics.State();
    }

    LoggingProvider Logging;
    EditorDocument Level{ Logging };
    AsyncTaskQueue Tasks{ 0 };
    PublishedAcoustics Acoustics{ Tasks };
};
} // namespace

TEST_F(PublishedAcousticsTest, AreReadOffTheOwnerThreadAndThenDrawn)
{
    Acoustics.Show(Published(), 1, Level);
    EXPECT_EQ(Acoustics.State(), PublishedAcousticsState::Loading);
    EXPECT_EQ(Acoustics.Shown(), nullptr);
    EXPECT_EQ(ShowAndRead(Published()), PublishedAcousticsState::Current);
    ASSERT_NE(Acoustics.Shown(), nullptr);
    EXPECT_FALSE(Acoustics.Shown()->empty());
    EXPECT_TRUE(PublishedAcousticsNote(Acoustics.State()).empty());

    const PublishedAcoustics::Lines first = Acoustics.Shown();
    ShowAndRead(Published());
    EXPECT_EQ(Acoustics.Shown(), first) << "read once for one cook";
    ShowAndRead(Published(), 2);
    EXPECT_NE(Acoustics.Shown(), first) << "a later cook is read again";

    Acoustics.Hide();
    EXPECT_EQ(Acoustics.State(), PublishedAcousticsState::Hidden);
    EXPECT_EQ(Acoustics.Shown(), nullptr);
}

TEST_F(PublishedAcousticsTest, SayWhenTheyAreNotWhatTheLevelIsNow)
{
    EXPECT_EQ(ShowAndRead(Published(std::nullopt)), PublishedAcousticsState::Unverified);
    EXPECT_EQ(ShowAndRead(Published()), PublishedAcousticsState::Current);
    Level.GetScene().CreateBrush(Vec3d::Zero(), Vec3d(1.0f, 1.0f, 1.0f));
    Level.MarkDirty();
    EXPECT_EQ(ShowAndRead(Published()), PublishedAcousticsState::Edited);
    EXPECT_NE(Acoustics.Shown(), nullptr) << "still drawn, and said to be old";
    EXPECT_FALSE(PublishedAcousticsNote(Acoustics.State()).empty());
    Level.MarkDirty(false);
    EXPECT_EQ(ShowAndRead(Published()), PublishedAcousticsState::Edited) << "saving does not cook";
    EXPECT_EQ(ShowAndRead(Published(Level.Revision()), 2), PublishedAcousticsState::Current);
}

TEST_F(PublishedAcousticsTest, AnEditMadeAndSavedBeforeTheyAreShownStillCounts)
{
    Level.MarkDirty();
    Level.MarkDirty(false);
    EXPECT_EQ(ShowAndRead(Published()), PublishedAcousticsState::Edited);
}

TEST_F(PublishedAcousticsTest, SayWhyThereAreNone)
{
    EXPECT_EQ(ShowAndRead(std::nullopt), PublishedAcousticsState::NotCooked);
    PublishAcoustics(std::vector<std::byte>(16));
    EXPECT_EQ(ShowAndRead(Published(), 2), PublishedAcousticsState::Unreadable);
    std::filesystem::remove(AcousticsPath());
    EXPECT_EQ(ShowAndRead(Published(), 3), PublishedAcousticsState::Unreadable);
    PublishScene(std::nullopt);
    EXPECT_EQ(ShowAndRead(Published(), 4), PublishedAcousticsState::NotCooked);
    Write(ScenePath(), std::vector<std::byte>(16));
    EXPECT_EQ(ShowAndRead(Published(), 5), PublishedAcousticsState::Unreadable);
    EXPECT_EQ(Acoustics.Shown(), nullptr);
}

TEST_F(PublishedAcousticsTest, AreAskedWithTheMaterialsTheLevelsContentDeclares)
{
    World& world = Level.GetScene().GetRegistry().Components;
    GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    if (tags == nullptr)
        tags = &world.AddResource<GameplayTagRegistry>();
    ASSERT_TRUE(tags->RegisterTag("surface.first").has_value());
    ASSERT_TRUE(tags->RegisterTag("surface.stone").has_value());
    std::vector<std::string> errors;
    world.AddResource<AcousticMaterials>().Declare(
        "", { .Surfaces = { { .Surface = "surface.stone", .DecibelsPerSolid = 33.0f } } }, *tags, errors);
    ShowAndRead(Published());
    const World* read = Acoustics.WorldToAsk();
    ASSERT_NE(read, nullptr);
    EXPECT_FLOAT_EQ(AcousticMaterialsOf(*read).Of(read->GetResource<GameplayTagRegistry>().FindTag("surface.stone")).DecibelsPerSolid, 33.0f);
}

TEST_F(PublishedAcousticsTest, AReadThatOutlivesWhatAskedForItIsDropped)
{
    Acoustics.Show(Published(), 1, Level);
    Tasks.PumpWork();
    Acoustics.Hide();
    Tasks.DrainCompletions();
    EXPECT_EQ(Acoustics.Shown(), nullptr);
    {
        PublishedAcoustics gone(Tasks);
        gone.Show(Published(), 1, Level);
        Tasks.PumpWork();
    }
    Tasks.DrainCompletions();
}

TEST_F(PublishedAcousticsTest, CanBeAskedHowSoundGoesAndWhatItsSurfacesAreCalled)
{
    EXPECT_EQ(Acoustics.WorldToAsk(), nullptr);
    ShowAndRead(Published());
    const World* read = Acoustics.WorldToAsk();
    ASSERT_NE(read, nullptr);
    ASSERT_EQ(read->GetResource<AcousticZones>().Count(), 1u);
    EXPECT_TRUE(read->GetResource<GameplayTagRegistry>().FindTag("surface.stone").IsValid());
    Acoustics.Hide();
    EXPECT_EQ(Acoustics.WorldToAsk(), nullptr);
}

TEST_F(PublishedAcousticsTest, VolumesAreAskedAsTheLevelHasThemNowWithoutAnotherCook)
{
    ShowAndRead(Published());
    ASSERT_NE(Acoustics.WorldToAsk(), nullptr);
    const Vec3d cave(3.0f, 0.0f, 0.0f);
    EXPECT_EQ(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.RoomAt(cave), nullptr);

    const EntityId placed = Level.GetScene().CreateEntity(cave);
    World& world = Level.GetScene().GetRegistry().Components;
    world.AddComponent<Collider>(placed,
                                 { .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true });
    world.AddComponent<AcousticRoom>(placed, {});
    world.AddComponent<AcousticEdge>(placed, { .Decibels = 8.0f });
    ShowAndRead(Published());
    EXPECT_NE(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.RoomAt(cave), nullptr);
    EXPECT_EQ(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.DecibelsBetween(cave, Vec3d::Zero()), 8.0f);

    world.RemoveComponent<AcousticRoom>(placed);
    ShowAndRead(Published());
    EXPECT_EQ(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.RoomAt(cave), nullptr);
}

TEST_F(PublishedAcousticsTest, AWorldLinkBetweenTwoPlacesOfTheLevelIsAskedAsItStandsNow)
{
    ShowAndRead(Published());
    World& world = Level.GetScene().GetRegistry().Components;
    const auto addEnd = [&](const Vec3d& at) {
        const EntityId entity = Level.GetScene().CreateEntity(at);
        world.AddComponent<LinkAperture>(entity, { .HalfExtents = Vec2d(0.2f, 0.2f) });
        return world.TryGet<PersistentIdComponent>(entity)->Id;
    };
    // Both look along -Z in the one room the published acoustics have, two metres a side.
    WorldLink link;
    link.EndpointA.Target = addEnd({ 0.5f, 1.0f, 1.5f });
    link.EndpointB.Target = addEnd({ 1.5f, 1.0f, 1.5f });
    const EntityId placed = Level.GetScene().CreateEntity(Vec3d::Zero());
    world.AddComponent<WorldLink>(placed, link);
    const auto passesLinks = [&] {
        ShowAndRead(Published());
        AcousticQuery query;
        query.StandAt(Acoustics.WorldToAsk()->GetResource<AcousticZones>(), { 0.5f, 1.0f, 0.5f });
        return query.Walked().PassesLinks();
    };
    EXPECT_TRUE(passesLinks());
    world.TryGet<WorldLink>(placed)->EndpointB = {};
    EXPECT_FALSE(passesLinks()) << "a link with one end joins nothing";
}

TEST_F(PublishedAcousticsTest, ABrushVolumeIsAskedAsTheBoxItCooksTo)
{
    EditorScene& scene = Level.GetScene();
    World& world = scene.GetRegistry().Components;
    const EntityId brush = scene.CreateBrush({ 10.0f, 1.0f, 0.0f }, { 3.0f, 1.0f, 2.0f });
    world.AddComponent<BrushVolume>(brush, {});
    world.AddComponent<AcousticRoom>(brush, {});
    std::vector<CookDiagnostic> diagnostics;
    WarnOfVolumesWithoutSensor(Level, diagnostics);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].Rule, "acoustic.volume.no_sensor");
    EXPECT_EQ(diagnostics[0].Severity, CookDiagnosticSeverity::Warning);

    world.AddComponent<VolumeSensor>(brush, {});
    diagnostics.clear();
    WarnOfVolumesWithoutSensor(Level, diagnostics);
    EXPECT_TRUE(diagnostics.empty());
    ShowAndRead(Published());
    ASSERT_NE(Acoustics.WorldToAsk(), nullptr);
    EXPECT_NE(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.RoomAt({ 12.9f, 1.9f, 1.9f }), nullptr);
    EXPECT_EQ(Acoustics.WorldToAsk()->GetResource<AcousticZones>().Volumes.RoomAt({ 13.1f, 1.0f, 0.0f }), nullptr);
}

TEST_F(PublishedAcousticsTest, AVolumeOnASolidColliderIsWarnedOf)
{
    const EntityId placed = Level.GetScene().CreateEntity(Vec3d::Zero());
    World& world = Level.GetScene().GetRegistry().Components;
    world.AddComponent<Collider>(placed, {});
    world.AddComponent<AcousticEdge>(placed, {});
    std::vector<CookDiagnostic> diagnostics;
    WarnOfVolumesWithoutSensor(Level, diagnostics);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_NE(diagnostics[0].Message.find("acoustic edge"), std::string::npos);
    world.TryGet<Collider>(placed)->IsTrigger = true;
    diagnostics.clear();
    WarnOfVolumesWithoutSensor(Level, diagnostics);
    EXPECT_TRUE(diagnostics.empty());
}

TEST_F(PublishedAcousticsTest, AHiddenBrushVolumeIsNotInTheGameAndNotWarnedOf)
{
    EditorScene& scene = Level.GetScene();
    World& world = scene.GetRegistry().Components;
    const EntityId brush = scene.CreateBrush({}, { 1.0f, 1.0f, 1.0f });
    world.AddComponent<BrushVolume>(brush, {});
    world.AddComponent<VolumeSensor>(brush, {});
    world.AddComponent<AcousticRoom>(brush, {});
    AcousticVolumes shown;
    AddPlacedVolumes(Level, shown);
    EXPECT_NE(shown.RoomAt({}), nullptr);

    scene.SetEntityVisible(brush, false);
    AcousticVolumes hidden;
    AddPlacedVolumes(Level, hidden);
    EXPECT_EQ(hidden.RoomAt({}), nullptr);
    std::vector<CookDiagnostic> diagnostics;
    WarnOfVolumesWithoutSensor(Level, diagnostics);
    EXPECT_TRUE(diagnostics.empty());
}

TEST_F(PublishedAcousticsTest, ATurnedAndScaledBrushVolumeIsWhereItIsDrawn)
{
    EditorScene& scene = Level.GetScene();
    World& world = scene.GetRegistry().Components;
    const EntityId brush = scene.CreateBrush({ 10.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f });
    world.AddComponent<BrushVolume>(brush, {});
    world.AddComponent<VolumeSensor>(brush, {});
    world.AddComponent<AcousticRoom>(brush, {});
    LocalTransform& place = *world.TryGet<LocalTransform>(brush);
    place.Value.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f);
    place.Value.Scale = Vec3d(1.0f, 1.0f, 4.0f);
    scene.RefreshDerivedTransforms();
    AcousticVolumes volumes;
    AddPlacedVolumes(Level, volumes);
    EXPECT_NE(volumes.RoomAt({ 13.5f, 0.0f, 0.0f }), nullptr);
    EXPECT_EQ(volumes.RoomAt({ 10.0f, 0.0f, 3.5f }), nullptr);
}
