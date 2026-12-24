#include "CookedSmapReaders.h"
#include "document/AcousticCookInput.h"
#include "document/DocumentAcousticCook.h"
#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"

#include "../support/CapturedLog.h"
#include "../support/CookedWorld.h"
#include "../support/ReadBytes.h"
#include "../support/AcousticBaking.h"
#include "../support/WalledRooms.h"

#include <core/assets/AssetPath.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <attributes/AttributeSet.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsTypes.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <project/CookProfile.h>
#include <render/PointLightComponent.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace WalledRooms;

namespace
{
namespace fs = std::filesystem;

const Vec3d kFirstRoom(3.0f, 1.5f, 3.0f);
const Vec3d kSecondRoom(9.0f, 1.5f, 3.0f);
const Vec3d kDoorway(6.1f, 1.05f, 3.0f);

void AddSolids(EditorScene& scene, const Level& level)
{
    for (const Aabb3d& solid : level.Solids)
        scene.CreateBrush(solid.Center(), solid.HalfExtent());
}

using Author = std::function<void(EditorDocument&)>;

const CookProfile& LightingOnly()
{
    return *std::ranges::find(BuiltInCookProfiles(), "lighting_only", &CookProfile::Id);
}

void AuthorTwoRooms(EditorDocument& document)
{
    AddSolids(document.GetScene(), TwoRooms(std::array{ kDoor }));
}

// Shuts the doorway from side to side.
const Vec3d kBoards(0.1f, 1.05f, 0.5f);

EntityId Place(EditorDocument& document, const Vec3d& at, const Vec3d& half)
{
    const EntityId prop = document.GetScene().CreateEntity(at);
    document.GetScene().GetRegistry().Components.AddComponent(prop, Collider{ .Shape = CollisionShape::MakeBox(half) });
    return prop;
}

// Two rooms, and a placed collider in the doorway between them.
Author WithProp(const std::function<void(EditorDocument&, EntityId)>& finish = [](EditorDocument&, EntityId) {})
{
    return [finish](EditorDocument& document) {
        AuthorTwoRooms(document);
        finish(document, Place(document, kDoorway, kBoards));
    };
}

class AcousticDocumentCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_acoustics_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        Material("stone", R"({ "version": 2, "surface": "surface.stone" })");
        Material("painted_stone", R"({ "version": 2, "surface": "surface.stone" })");
        Material("plain", R"({ "version": 2 })");
        Log = &Logging.AddSink<CapturedLog>();
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    void Material(const std::string& name, std::string_view text) const
    {
        const fs::path path = Root / "materials" / (name + ".smat");
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::trunc) << text;
    }

    fs::path AuthorLevel(const Author& author, const std::string& material)
    {
        EditorDocument document(Logging);
        document.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/" + material + ".smat" });
        author(document);
        const fs::path level = Root / "levels/rooms.json";
        fs::create_directories(level.parent_path());
        EXPECT_TRUE(document.SaveAs(level.generic_string()));
        return level;
    }

    DocumentCookResult Cook(const Author& author, const std::string& material = "stone", bool force = false)
    {
        return CookDocument(AuthorLevel(author, material), Root, 16.0, &Logging, nullptr, {},
                            { .Profile = nullptr, .ForceRebuild = force });
    }

    [[nodiscard]] fs::path FilePath() const { return Root / ".cooked/levels/rooms/acoustics.sacoustic"; }

    [[nodiscard]] AcousticZoneFile Decoded() const
    {
        AcousticZoneFile file;
        std::string error;
        EXPECT_TRUE(DecodeAcousticZoneFile(ReadBytes(FilePath()), file, &error)) << error;
        return file;
    }

    [[nodiscard]] static bool Reused(const DocumentCookResult& result)
    {
        return std::ranges::find(result.ReusedSteps, CookStepIds::Acoustics) != result.ReusedSteps.end();
    }

    fs::path Root;
    LoggingProvider Logging;
    CapturedLog* Log = nullptr;
};
} // namespace

TEST_F(AcousticDocumentCookTest, TwoRoomsCookToTheirAirAndTheDoorwayBetween)
{
    const DocumentCookResult cooked = Cook(AuthorTwoRooms);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    EXPECT_EQ(ReadCookedScene(cooked.CookedScenePath).Sidecars.Acoustics.value().Path,
              "asset://levels/rooms/acoustics.sacoustic");

    const AcousticZoneFile file = Decoded();
    const std::uint32_t first = FindAcousticNode(file.Zone, kFirstRoom);
    const std::uint32_t second = FindAcousticNode(file.Zone, kSecondRoom);
    const std::uint32_t overTheRoof = FindAcousticNode(file.Zone, kFirstRoom + Vec3d(0.0f, 6.0f, 0.0f));
    ASSERT_NE(first, kNoAcousticNode);
    ASSERT_NE(second, kNoAcousticNode);
    EXPECT_NE(first, second);
    EXPECT_NE(overTheRoof, kNoAcousticNode);
    ASSERT_EQ(file.Zone.Openings.size(), 1u);
    EXPECT_NEAR(file.Zone.Openings[0].Area, 2.1f, 0.15f);
    EXPECT_NEAR(file.Zone.Openings[0].Frame.Origin.Z, 3.0f, 0.1f);

    ASSERT_TRUE(cooked.Acoustics.has_value());
    EXPECT_EQ(cooked.Acoustics->NodeCount, 3u);
    EXPECT_EQ(cooked.Acoustics->OpeningCount, 1u);
    EXPECT_EQ(cooked.Acoustics->SmallestCell, AcousticBakeParams{}.SmallestCell);
    EXPECT_TRUE(cooked.Diagnostics.empty());
}

TEST_F(AcousticDocumentCookTest, SurfacesAreWhatTheMaterialsNameThem)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms, "stone").Success);
    const AcousticZoneFile stone = Decoded();
    EXPECT_EQ(stone.SurfaceNames, (std::vector<std::string>{ "", "surface.stone" }));
    EXPECT_EQ(std::ranges::count(stone.Zone.SurfaceMaterials, 1), stone.Zone.OwnSurfaceCount);

    ASSERT_TRUE(Cook(AuthorTwoRooms, "plain").Success);
    const AcousticZoneFile plain = Decoded();
    EXPECT_EQ(plain.SurfaceNames, std::vector<std::string>{ "" });
    EXPECT_EQ(std::ranges::count(plain.Zone.SurfaceMaterials, 0), plain.Zone.OwnSurfaceCount);
}

TEST_F(AcousticDocumentCookTest, ABodyThatMovesIsNotPartOfTheWalls)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const std::vector<std::byte> open = ReadBytes(FilePath());

    const DocumentCookResult withDoor = Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        World& world = document.GetScene().GetRegistry().Components;
        const EntityId door = document.GetScene().CreateEntity(kDoorway);
        world.AddComponent(door, RigidBody{ .Motion = BodyMotion::Kinematic });
        Collider shut;
        shut.Shape = CollisionShape::MakeBox({ 0.1f, 1.05f, 0.5f });
        world.AddComponent(door, shut);
    });
    ASSERT_TRUE(withDoor.Success) << withDoor.Error;
    EXPECT_EQ(ReadBytes(FilePath()), open);
    EXPECT_TRUE(Reused(withDoor)) << "nothing the bake reads is different";

    ASSERT_TRUE(Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        document.GetScene().CreateBrush(kDoorway, Vec3d(0.1f, 1.05f, 0.5f));
    }).Success);
    EXPECT_TRUE(Decoded().Zone.Openings.empty()) << "a brush in the same place is a wall";
}

TEST_F(AcousticDocumentCookTest, APlacedColliderThatNeverMovesIsAWallToSoundAndToNothingElse)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const fs::path collision = Root / ".cooked/levels/rooms/collision.scol";
    const std::vector<std::byte> brushes = ReadBytes(collision);
    ASSERT_FALSE(brushes.empty());

    const DocumentCookResult boarded = Cook(WithProp());
    ASSERT_TRUE(boarded.Success) << boarded.Error;
    EXPECT_FALSE(Reused(boarded));
    EXPECT_TRUE(Decoded().Zone.Openings.empty());
    EXPECT_EQ(ReadBytes(collision), brushes) << "it is a body of its own when the level runs";

    ASSERT_TRUE(Cook(WithProp([](EditorDocument& document, EntityId prop) {
        document.GetScene().GetRegistry().Components.AddComponent(prop, RigidBody{ .Motion = BodyMotion::Static });
    })).Success);
    EXPECT_TRUE(Decoded().Zone.Openings.empty());
}

TEST_F(AcousticDocumentCookTest, APlacedColliderStandsAsItsEntityIsTurnedAndScaled)
{
    ASSERT_TRUE(Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        Transform3f place(kDoorway, Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f),
                          { 5.0f, 1.0f, 0.2f });
        const EntityId prop = document.GetScene().CreateEntity(place, "Boards");
        document.GetScene().GetRegistry().Components.AddComponent(
            prop, Collider{ .Shape = CollisionShape::MakeBox({ 0.1f, 1.05f, 0.5f }) });
    }).Success);
    EXPECT_TRUE(Decoded().Zone.Openings.empty());
}

TEST_F(AcousticDocumentCookTest, WhatMayBeElsewhereWhenTheLevelRunsIsNoWall)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const std::vector<std::byte> open = ReadBytes(FilePath());
    SetEditorModuleVocabulary([](World& world) {
        std::string refusal;
        ASSERT_TRUE(world.AddResource<CollisionProfiles>().AddProfile("Player Clip", std::array<std::string, 1>{ "World" },
                                                                      std::array<std::string, 1>{ "Character" }, refusal))
            << refusal;
    });
    using Finish = std::function<void(EditorDocument&, EntityId)>;
    const auto hangOn = [](const auto& mover) -> Finish {
        return [mover](EditorDocument& document, EntityId prop) {
            const EntityId carrier = document.GetScene().CreateEntity(kFirstRoom);
            const EntityId between = document.GetScene().CreateEntity(kFirstRoom);
            document.GetScene().GetRegistry().Components.AddComponent(carrier, mover);
            ASSERT_TRUE(document.GetScene().SetParent(between, carrier));
            ASSERT_TRUE(document.GetScene().SetParent(prop, between));
        };
    };
    const std::pair<const char*, Finish> cases[] = {
        { "a sensor",
          [](EditorDocument& document, EntityId prop) {
              document.GetScene().GetRegistry().Components.TryGet<Collider>(prop)->IsTrigger = true;
          } },
        { "a clip for characters alone",
          [](EditorDocument& document, EntityId prop) {
              World& world = document.GetScene().GetRegistry().Components;
              world.TryGet<Collider>(prop)->Profile = CollisionProfilesOf(world).Find("Player Clip");
          } },
        { "a barrel that can be shot to pieces",
          [](EditorDocument& document, EntityId prop) {
              document.GetScene().GetRegistry().Components.AddComponent(prop, AttributeSet{});
          } },
        { "a loose crate",
          [](EditorDocument& document, EntityId prop) {
              document.GetScene().GetRegistry().Components.AddComponent(prop, RigidBody{});
          } },
        { "a seat on a lift", hangOn(RigidBody{ .Motion = BodyMotion::Kinematic }) },
        { "a shield on a character", hangOn(CharacterController{}) },
    };
    for (const auto& [what, finish] : cases)
    {
        const DocumentCookResult cooked = Cook(WithProp(finish));
        ASSERT_TRUE(cooked.Success) << what << ": " << cooked.Error;
        EXPECT_EQ(ReadBytes(FilePath()), open) << what;
    }
    SetEditorModuleVocabulary({});
}

TEST_F(AcousticDocumentCookTest, ABrushIsAWallByItsOwnSettingsAndNotByAColliderPutOnIt)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const std::vector<std::byte> open = ReadBytes(FilePath());
    ASSERT_TRUE(Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        World& world = document.GetScene().GetRegistry().Components;
        const EntityId mist = document.GetScene().CreateBrush(kDoorway, kBoards);
        BrushCookSettings settings;
        settings.Collision = BrushCollision::None;
        world.AddComponent(mist, settings);
        world.AddComponent(mist, Collider{ .Shape = CollisionShape::MakeBox(kBoards) });
    }).Success);
    EXPECT_EQ(ReadBytes(FilePath()), open);
}

TEST_F(AcousticDocumentCookTest, APropTooSmallForSoundToNoticeBakesNothingAgain)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const auto withTurned = [](const CollisionShape& shape) -> Author {
        return [shape](EditorDocument& document) {
            AuthorTwoRooms(document);
            const EntityId prop = document.GetScene().CreateEntity(
                Transform3f(kFirstRoom, Quatf::FromAxisAngle(Vec3d::Up(), 0.7f), Vec3d::One()), "Prop");
            document.GetScene().GetRegistry().Components.AddComponent(prop, Collider{ .Shape = shape });
        };
    };
    EXPECT_TRUE(Reused(Cook(withTurned(CollisionShape::MakeBox({ 0.37f, 0.37f, 0.37f })))));
    EXPECT_TRUE(Reused(Cook(withTurned(CollisionShape::MakeSphere(0.37f)))));
    EXPECT_TRUE(Reused(Cook(withTurned(CollisionShape::MakeCapsule(0.1f, 0.27f)))));
    EXPECT_FALSE(Reused(Cook(withTurned(CollisionShape::MakeBox({ 0.38f, 0.38f, 0.38f })))));
    EXPECT_FALSE(Reused(Cook(withTurned(CollisionShape::MakeSphere(0.38f)))));
    EXPECT_FALSE(Reused(Cook(withTurned(CollisionShape::MakeCapsule(0.1f, 0.28f)))));
}

TEST_F(AcousticDocumentCookTest, APlacedColliderIsMadeOfWhatItNames)
{
    SetEditorModuleVocabulary([](World& world) {
        ASSERT_TRUE(world.GetResource<GameplayTagRegistry>().RegisterTag("surface.metal").has_value());
    });
    const DocumentCookResult cooked = Cook(WithProp([](EditorDocument& document, EntityId prop) {
        World& world = document.GetScene().GetRegistry().Components;
        world.TryGet<Collider>(prop)->SurfaceKind = world.GetResource<GameplayTagRegistry>().FindTag("surface.metal");
    }));
    SetEditorModuleVocabulary({});
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const AcousticZoneFile file = Decoded();
    EXPECT_EQ(file.SurfaceNames, (std::vector<std::string>{ "", "surface.stone", "surface.metal" }));
    EXPECT_EQ(std::ranges::count(file.Zone.SurfaceMaterials, 2), 12) << "a box's triangles";
}

TEST_F(AcousticDocumentCookTest, PlacedCollidersOfMoreSurfacesThanFitAreWallsOfNoSurfaceAndTheCookSaysSo)
{
    const auto tagOf = [](std::size_t number) { return "surface.number_" + std::to_string(number); };
    SetEditorModuleVocabulary([tagOf](World& world) {
        for (std::size_t number = 0; number < kMaxSurfacesOfMesh; ++number)
            ASSERT_TRUE(world.GetResource<GameplayTagRegistry>().RegisterTag(tagOf(number)).has_value());
    });
    const auto cookWith = [&](std::size_t surfaces) {
        return Cook([&](EditorDocument& document) {
            World& world = document.GetScene().GetRegistry().Components;
            for (std::size_t number = 0; number < surfaces; ++number)
            {
                const EntityId prop = Place(document, { 3.0f * static_cast<float>(number), 0.0f, 0.0f }, Vec3d::One());
                world.TryGet<Collider>(prop)->SurfaceKind =
                    world.GetResource<GameplayTagRegistry>().FindTag(tagOf(number));
            }
        });
    };
    const auto leftOut = [](const DocumentCookResult& cooked) {
        return std::ranges::count(cooked.Diagnostics, "acoustics.surfaces.too_many", &CookDiagnostic::Rule);
    };
    EXPECT_EQ(leftOut(cookWith(kMaxSurfacesOfMesh - 1)), 0);
    const DocumentCookResult past = cookWith(kMaxSurfacesOfMesh);
    SetEditorModuleVocabulary({});
    ASSERT_TRUE(past.Success) << past.Error;
    EXPECT_EQ(leftOut(past), 1);
    EXPECT_EQ(Decoded().SurfaceNames.size(), kMaxSurfacesOfMesh);
    EXPECT_EQ(std::ranges::count(Decoded().Zone.SurfaceMaterials, 0), 12);
}

TEST_F(AcousticDocumentCookTest, ADoorDeepInAThickWallGetsAnOpeningWhereItIsPlaced)
{
    constexpr float kThick = 4.0f;
    const auto withDoor = [](float into, const Vec3d& halfExtents) -> Author
    {
        return [into, halfExtents](EditorDocument& document) {
            AddSolids(document.GetScene(), TwoRooms(std::array{ kDoor }, kThick));
            World& world = document.GetScene().GetRegistry().Components;
            const EntityId door = document.GetScene().CreateEntity({ kRoom + into, 0.0f, 3.0f });
            Collider shut;
            shut.Shape = CollisionShape::MakeBox(halfExtents);
            shut.Shape.Center = { 0.0f, 1.05f, 0.0f };
            world.AddComponent(door, shut);
            world.AddComponent(door, SoundBlocker{});
        };
    };
    const auto openings = [this](float into)
    {
        const AcousticZone zone = Decoded().Zone;
        return std::ranges::count_if(zone.Openings, [&](const AcousticOpening& opening)
                                     { return std::abs(opening.Frame.Origin.X - (kRoom + into)) < 0.01f; });
    };
    const Vec3d flat(0.05f, 1.05f, 0.5f);
    ASSERT_TRUE(Cook(withDoor(1.5f, flat)).Success);
    EXPECT_EQ(openings(1.5f), 1);

    const DocumentCookResult moved = Cook(withDoor(2.5f, flat));
    ASSERT_TRUE(moved.Success);
    EXPECT_FALSE(Reused(moved)) << "the door is placed elsewhere";
    EXPECT_EQ(openings(2.5f), 1);
    EXPECT_TRUE(Reused(Cook(withDoor(2.5f, flat))));

    ASSERT_TRUE(Cook(withDoor(2.5f, { 0.5f, 0.5f, 0.5f })).Success);
    EXPECT_EQ(openings(2.5f), 0) << "a crate does not say which way it shuts a passage";
}

TEST_F(AcousticDocumentCookTest, OnlyWhatTheBakeReadsBakesItAgain)
{
    const DocumentCookResult first = Cook(AuthorTwoRooms, "stone");
    ASSERT_TRUE(first.Success);
    EXPECT_FALSE(Reused(first));
    const std::vector<std::byte> baked = ReadBytes(FilePath());

    const DocumentCookResult repainted = Cook(AuthorTwoRooms, "painted_stone");
    ASSERT_TRUE(repainted.Success);
    EXPECT_NE(repainted.ContentHash, first.ContentHash);
    EXPECT_TRUE(Reused(repainted));
    EXPECT_EQ(repainted.Acoustics, first.Acoustics);
    EXPECT_EQ(ReadBytes(FilePath()), baked);

    const DocumentCookResult lit = Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        EditorScene& scene = document.GetScene();
        scene.GetRegistry().Components.AddComponent(scene.CreateEntity(kFirstRoom), PointLightComponent{});
    }, "painted_stone");
    ASSERT_TRUE(lit.Success);
    EXPECT_TRUE(Reused(lit));

    const DocumentCookResult resurfaced = Cook(AuthorTwoRooms, "plain");
    ASSERT_TRUE(resurfaced.Success);
    EXPECT_FALSE(Reused(resurfaced)) << "it is made of something else";

    const DocumentCookResult moved = Cook([](EditorDocument& document) {
        AuthorTwoRooms(document);
        document.GetScene().CreateBrush(kFirstRoom, Vec3d(0.5f, 0.5f, 0.5f));
    }, "plain");
    ASSERT_TRUE(moved.Success);
    EXPECT_FALSE(Reused(moved));
}

TEST_F(AcousticDocumentCookTest, ACookWithNothingToDoStillSaysWhatTheAcousticsAre)
{
    const DocumentCookResult first = Cook(AuthorTwoRooms);
    const DocumentCookResult again = Cook(AuthorTwoRooms);
    ASSERT_TRUE(again.Success);
    ASSERT_TRUE(again.CacheHit);
    EXPECT_TRUE(again.Acoustics.has_value());
    EXPECT_EQ(again.Acoustics, first.Acoustics);
}

TEST_F(AcousticDocumentCookTest, OneTargetReusesWhatAnotherBakedFromTheSameWalls)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms, "plain").Success);
    const std::vector<std::byte> plain = ReadBytes(FilePath());
    ASSERT_TRUE(Cook(AuthorTwoRooms, "stone").Success);
    ASSERT_NE(ReadBytes(FilePath()), plain) << "the last bake kept is of something else";
    AuthorLevel(AuthorTwoRooms, "plain");
    const DocumentCookResult zone = CookDocument(Root / "levels/rooms.json", Root, 16.0, &Logging, nullptr, {},
                                                 { .OutputNamespace = "_world-generations/world/1" });
    ASSERT_TRUE(zone.Success) << zone.Error;
    EXPECT_FALSE(zone.CacheHit);
    EXPECT_TRUE(Reused(zone));
    EXPECT_EQ(ReadBytes(fs::path(zone.CookedScenePath).replace_extension() / "acoustics.sacoustic"), plain);
}

TEST_F(AcousticDocumentCookTest, AForcedRecookIsByteIdentical)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    const std::vector<std::byte> first = ReadBytes(FilePath());
    const DocumentCookResult forced = Cook(AuthorTwoRooms, "stone", true);
    ASSERT_TRUE(forced.Success);
    EXPECT_FALSE(Reused(forced));
    EXPECT_EQ(ReadBytes(FilePath()), first);
}

TEST_F(AcousticDocumentCookTest, ALevelLeftWithNothingSolidDropsItsAcoustics)
{
    ASSERT_TRUE(Cook(AuthorTwoRooms).Success);
    ASSERT_TRUE(fs::exists(FilePath()));
    const DocumentCookResult emptied =
        Cook([](EditorDocument& document) { document.GetScene().CreateEntity(Vec3d::Zero()); });
    ASSERT_TRUE(emptied.Success) << emptied.Error;
    EXPECT_FALSE(emptied.Acoustics.has_value());
    EXPECT_FALSE(ReadCookedScene(emptied.CookedScenePath).Sidecars.Acoustics.has_value());
    EXPECT_FALSE(fs::exists(FilePath()));
}

namespace
{
// Four walls and a floor under a sky, or under the slab a neighbour lays over them.
class AcousticWorldCookTest : public AcousticDocumentCookTest
{
protected:
    void SetUp() override
    {
        AcousticDocumentCookTest::SetUp();
        Material("dev/gray", R"({ "version": 2 })");
        World_.NewWorld("Rooms");
        Neighbour = World_.AddZone(World_.Manifest().Graphs[0].Id, "Neighbour");
        for (const Aabb3d& solid : TwoRooms(std::array{ kDoor }).Solids)
            if (solid.Min.Y < kHeight)
                World_.FocusDocument().GetScene().CreateBrush(solid.Center(), solid.HalfExtent());
        EXPECT_TRUE(World_.SetFocusZone(Neighbour));
        AddToNeighbour({ 5000.0f, 0.0f, 0.0f });
        EXPECT_TRUE(World_.SaveWorldAs((Root / "rooms.sworld").string()));
    }

    void AddToNeighbour(const Vec3d& centre, const Vec3d& half = { 0.5f, 0.5f, 0.5f },
                        const BrushCookSettings& settings = {})
    {
        EditorScene& scene = World_.FocusDocument().GetScene();
        scene.GetRegistry().Components.AddComponent(scene.CreateBrush(centre, half), settings);
        World_.FocusDocument().MarkDirty();
    }

    // The first zone, as cooked now.
    ZoneHeader CookFirstZone(const CookProfile* profile = nullptr)
    {
        EXPECT_TRUE(World_.SaveWorld());
        const WorldCookResult cooked = CookWorld(World_, Root, 16.0, Logging, nullptr, {}, { .Profile = profile });
        EXPECT_TRUE(cooked.Success) << cooked.Error;
        return ReadCookedWorld(cooked.CookedManifestPath).Zones.at(0);
    }

    DocumentCookResult CookFirstZoneAlone(const CookProfile* profile = nullptr)
    {
        return CookDocument(World_.ResolveScenePath(World_.Manifest().Zones.at(0).SceneRef), Root, 16.0, &Logging,
                            nullptr, {}, { .Profile = profile });
    }

    [[nodiscard]] static std::string AcousticsPathOf(const fs::path& cookedScene)
    {
        return ReadCookedScene(cookedScene).Sidecars.Acoustics.value().Path;
    }

    [[nodiscard]] fs::path CookedFile(std::string_view assetPath) const
    {
        return Root / ".cooked" / ContentRelativePath(assetPath);
    }

    // A roof only the neighbour has, so the zone's air is not the same with it as without.
    void RoofFromTheNeighbour() { AddToNeighbour({ 6.1f, 3.1f, 3.0f }, { 7.0f, 0.1f, 4.0f }); }

    [[nodiscard]] AcousticZone AcousticsOf(const ZoneHeader& zone) const
    {
        fs::path path = CookedSceneFile(Root, zone.CookedSceneRef);
        AcousticZoneFile file;
        std::string error;
        EXPECT_TRUE(DecodeAcousticZoneFile(ReadBytes(path.replace_extension() / "acoustics.sacoustic"), file, &error))
            << error;
        return std::move(file.Zone);
    }

    WorldDocument World_{ Logging };
    ZoneId Neighbour;
};
} // namespace

TEST_F(AcousticWorldCookTest, AZoneCookedAloneFirstStillPublishesItsAcousticsInTheWorldsFolder)
{
    const DocumentCookResult alone = CookFirstZoneAlone();
    ASSERT_TRUE(alone.Success) << alone.Error;
    const ZoneHeader zone = CookFirstZone();
    const fs::path scene = CookedSceneFile(Root, zone.CookedSceneRef);
    EXPECT_EQ(CookedFile(AcousticsPathOf(scene)), fs::path(scene).replace_extension() / "acoustics.sacoustic");
    EXPECT_FALSE(AcousticsOf(zone).Nodes.empty());
}

TEST_F(AcousticWorldCookTest, AWorldKeepsItsOwnAcousticsWhenAZoneIsCookedAloneInBetween)
{
    RoofFromTheNeighbour();
    const std::string worlds = AcousticsPathOf(CookedSceneFile(Root, CookFirstZone().CookedSceneRef));
    const std::vector<std::byte> roofed = ReadBytes(CookedFile(worlds));

    const DocumentCookResult alone = CookFirstZoneAlone();
    ASSERT_TRUE(alone.Success) << alone.Error;
    ASSERT_NE(ReadBytes(CookedFile(AcousticsPathOf(alone.CookedScenePath))), roofed);

    const std::string kept = AcousticsPathOf(CookedSceneFile(Root, CookFirstZone(&LightingOnly()).CookedSceneRef));
    EXPECT_EQ(kept, worlds);
    EXPECT_EQ(ReadBytes(CookedFile(kept)), roofed);
}

TEST_F(AcousticWorldCookTest, AZoneCookedAloneKeepsItsOwnAcousticsWhenItsWorldIsCookedInBetween)
{
    RoofFromTheNeighbour();
    ASSERT_TRUE(World_.SaveWorld());
    const DocumentCookResult alone = CookFirstZoneAlone();
    ASSERT_TRUE(alone.Success) << alone.Error;
    const std::string own = AcousticsPathOf(alone.CookedScenePath);
    const std::vector<std::byte> open = ReadBytes(CookedFile(own));
    ASSERT_NE(ReadBytes(CookedFile(AcousticsPathOf(CookedSceneFile(Root, CookFirstZone().CookedSceneRef)))), open);

    const DocumentCookResult relit = CookFirstZoneAlone(&LightingOnly());
    ASSERT_TRUE(relit.Success) << relit.Error;
    EXPECT_EQ(AcousticsPathOf(relit.CookedScenePath), own);
    EXPECT_EQ(ReadBytes(CookedFile(own)), open);
}

TEST_F(AcousticWorldCookTest, ANeighboursWallsInReachStopTheAirAndOnesPastItChangeNothing)
{
    const Vec3d overhead = kFirstRoom + Vec3d(0.0f, 4.0f, 0.0f);
    const auto meets = [](const AcousticZone& zone, const Vec3d& a, const Vec3d& b) {
        const std::uint32_t from = FindAcousticNode(zone, a);
        const std::uint32_t to = FindAcousticNode(zone, b);
        return from == to || std::ranges::any_of(zone.Openings, [&](const AcousticOpening& opening) {
            return (opening.NodeA == from && opening.NodeB == to) || (opening.NodeA == to && opening.NodeB == from);
        });
    };
    const ZoneHeader roofless = CookFirstZone();
    EXPECT_TRUE(meets(AcousticsOf(roofless), kFirstRoom, overhead));

    AddToNeighbour({ 5010.0f, 0.0f, 0.0f });
    EXPECT_EQ(CookFirstZone().CookedContentHash, roofless.CookedContentHash) << "past anything it reads";

    BrushCookSettings mist;
    mist.Collision = BrushCollision::None;
    AddToNeighbour({ 6.1f, 3.5f, 3.0f }, { 7.0f, 0.1f, 4.0f }, mist);
    EXPECT_EQ(CookFirstZone().CookedContentHash, roofless.CookedContentHash) << "nothing collides with it";

    RoofFromTheNeighbour();
    const ZoneHeader roofed = CookFirstZone();
    EXPECT_NE(roofed.CookedContentHash, roofless.CookedContentHash);
    const AcousticZone zone = AcousticsOf(roofed);
    EXPECT_FALSE(meets(zone, kFirstRoom, overhead));
    EXPECT_TRUE(meets(zone, kFirstRoom, kSecondRoom));
    EXPECT_LT(zone.OwnSurfaceCount, zone.Surfaces.Triangles().size()) << "the roof is the neighbour's to count";
}

TEST_F(AcousticWorldCookTest, ANeighboursPlacedColliderIsReadAsItsBrushesAre)
{
    const ZoneHeader open = CookFirstZone();
    Place(World_.FocusDocument(), kDoorway, kBoards);
    World_.FocusDocument().MarkDirty();
    const ZoneHeader boarded = CookFirstZone();
    EXPECT_NE(boarded.CookedContentHash, open.CookedContentHash);
    const AcousticZone zone = AcousticsOf(boarded);
    EXPECT_EQ(zone.Surfaces.Triangles().size() - zone.OwnSurfaceCount, 12u);
}

TEST(AcousticCookInput, NeighboursAreReadInAnOrderOfTheirOwn)
{
    StaticCollisionGeometry solid;
    solid.Positions = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 4.0f }, { 4.0f, 0.0f, 0.0f } };
    solid.Indices = { 0, 1, 2 };
    solid.TriangleSurfaces = { 0 };
    solid.Bounds = Aabb3d({ 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 4.0f });
    const auto over = [](float x) {
        ProbeHaloZone zone;
        zone.Solids = { { { x, 2.0f, 0.0f }, { x, 2.0f, 1.0f }, { x + 1.0f, 2.0f, 0.0f } } };
        return zone;
    };
    const std::array forward{ over(1.0f), over(2.0f), over(50.0f) };
    const std::array backward{ over(2.0f), over(1.0f) };
    const AcousticCookInput one = CollectAcousticCookInput(solid, forward, {}).value();
    const AcousticCookInput other = CollectAcousticCookInput(solid, backward, {}).value();
    ASSERT_EQ(one.NeighbourSolids.size(), 2u);
    ASSERT_EQ(other.NeighbourSolids.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i)
        EXPECT_EQ(one.NeighbourSolids[i].V0, other.NeighbourSolids[i].V0);
    EXPECT_GT(one.Zone.Max.Y, 2.0f) << "the air over open ground";
    EXPECT_FALSE(CollectAcousticCookInput({}, forward, {}).has_value());
}

TEST(AcousticCookInput, ANeighboursDoorIsReadLikeTheZonesOwn)
{
    StaticCollisionGeometry solid;
    solid.Positions = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 4.0f }, { 4.0f, 0.0f, 0.0f } };
    solid.Indices = { 0, 1, 2 };
    solid.TriangleSurfaces = { 0 };
    solid.Bounds = Aabb3d({ 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 4.0f });
    const ApertureFrame narrow = DoorAcrossX({ 2.0f, 1.0f, 2.0f }, { 0.5f, 1.0f });
    const ApertureFrame wide = DoorAcrossX({ 2.0f, 1.0f, 2.0f }, { 0.8f, 1.0f });
    const auto partingsWith = [&](const ApertureFrame& own, const ApertureFrame& neighbours) {
        ProbeHaloZone neighbour;
        neighbour.Partings = { neighbours, DoorAcrossX({ 50.0f, 1.0f, 2.0f }, { 0.5f, 1.0f }) };
        return CollectAcousticCookInput(solid, std::span(&neighbour, 1), std::span(&own, 1)).value().Partings;
    };
    const std::vector<ApertureFrame> partings = partingsWith(narrow, wide);
    EXPECT_EQ(partings.size(), 2u) << "one is out of reach";
    EXPECT_EQ(partings, partingsWith(wide, narrow)) << "whoever has which, the order is the same";
}

TEST(AcousticDiagnostics, SayHowABakeFellShort)
{
    const AcousticBakeParams asked{ .SmallestCell = 0.5f, .MaxCells = 100, .MaxNodes = 8 };
    const auto rulesFor = [&](const AcousticCookSummary& summary) {
        std::vector<std::string> rules;
        for (const CookDiagnostic& diagnostic : AcousticDiagnostics("levels/hall", summary, asked))
            rules.push_back(diagnostic.Rule);
        return rules;
    };
    AcousticCookSummary summary{ .NodeCount = 8, .OpeningCount = 2, .CellCount = 100, .SmallestCell = 0.5f, .GapsLeftOut = 0, .PartingsLeftOut = 0 };
    EXPECT_EQ(rulesFor(summary), std::vector<std::string>{});
    summary.SmallestCell = 1.0f;
    summary.GapsLeftOut = 3;
    summary.PartingsLeftOut = 2;
    EXPECT_EQ(rulesFor(summary), (std::vector<std::string>{ "acoustics.cells.coarse", "acoustics.gaps.left_out",
                                                            "acoustics.partings.left_out" }));
    EXPECT_FALSE(HasCookErrors(AcousticDiagnostics("levels/hall", summary, asked)));

    summary = { .NodeCount = 9, .OpeningCount = 0, .CellCount = 100, .SmallestCell = 0.5f, .GapsLeftOut = 0, .PartingsLeftOut = 0 };
    const std::vector<CookDiagnostic> failed = AcousticDiagnostics("levels/hall", summary, asked);
    ASSERT_EQ(failed.size(), 1u);
    EXPECT_TRUE(HasCookErrors(failed));
    for (const char* said : { "'levels/hall'", "9 nodes", "have 8" })
        EXPECT_NE(failed[0].Message.find(said), std::string::npos) << failed[0].Message;
}
