// A sensor volume brush reaches the cooked level as its own entity -- identity,
// transform and components intact -- carrying a sensor collider fitted to the
// box it is, and never as geometry. A volume that is not exactly a box is
// refused by name rather than approximated.

#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/DocumentCook.h"
#include "document/DocumentCookRequest.h"
#include "document/DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityNameComponent.h"
#include "document/LinkCook.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <assets/cook/CookDiagnostic.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/ResponseSet.h>
#include <logic/Responses.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/SensorFilter.h>
#include <project/CookProfile.h>
#include <world/identity/PersistentIdComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <string>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kSequence = R"({"conditions": [], "commands": [
    {"verb": "movement.launch", "arguments": {"target": {"port": "activator"}, "speed": 12}}]})";

std::string BindingsText()
{
    return R"({"enter": {"on": "sensor.enter", "sequence": )" + std::string(kSequence) + "}}";
}

class TriggerVolumeCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_trigger_cook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc) << "{}";
        Doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        Profile.Id = "collision_only_test";
        Profile.Name = "Collision Only Test";
        Profile.TargetSteps = { std::string(CookStepIds::Collision) };
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    World& Entities() { return Doc.GetScene().GetRegistry().Components; }

    EntityId TriggerVolume(const Transform3f& transform, BrushMesh mesh, std::string_view name)
    {
        const EntityId entity = Doc.GetScene().CreateBrushFromMesh(transform, std::move(mesh));
        Entities().AddComponent(entity, BrushVolume{});
        Entities().AddComponent(entity, VolumeSensor{});
        Entities().AddComponent(entity, Responses{});
        if (EntityNameComponent* named = Entities().TryGet<EntityNameComponent>(entity))
            named->Value = InlineString<64>(name);
        else
            Entities().AddComponent(entity, EntityNameComponent{ InlineString<64>(name) });
        EXPECT_TRUE(SetResponseBindings(Entities(), entity, *JsonParse(BindingsText())));
        return entity;
    }

    std::optional<DocumentCookInput> Cook(std::string* error = nullptr)
    {
        Doc.GetScene().RefreshDerivedTransforms();
        return CollectLevelCookInput(Doc, Root, 16.0, Logging, nullptr, {},
                                     DocumentCookOptions{ .Profile = &Profile }, error);
    }

    std::ptrdiff_t WarningsOf(std::string_view rule)
    {
        std::string error;
        const std::optional<DocumentCookInput> input = Cook(&error);
        EXPECT_TRUE(input.has_value()) << error;
        return input ? std::ranges::count(input->Snapshot().AuthoringDiagnostics, rule, &CookDiagnostic::Rule) : -1;
    }

    // The cooked entity carrying `entity`'s persistent identity.
    static const JsonValue* CookedEntity(const DocumentCookInput& input, const World& world, EntityId entity)
    {
        const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(entity);
        const JsonValue* entities = input.Snapshot().PassthroughScene.Find("entities");
        if (id == nullptr || entities == nullptr)
            return nullptr;
        const std::string wanted = PersistentEntityIdToString(id->Id);
        for (const JsonValue& cooked : entities->AsArray())
        {
            const JsonValue* components = cooked.Find("components");
            const JsonValue* persistent = components != nullptr ? components->Find("persistent_id") : nullptr;
            const JsonValue* text = persistent != nullptr ? persistent->Find("id") : nullptr;
            if (text != nullptr && text->IsString() && text->AsString() == wanted)
                return &cooked;
        }
        return nullptr;
    }

    fs::path Root;
    LoggingProvider Logging;
    EditorDocument Doc{ Logging };
    CookProfile Profile;
};

BrushMesh Shifted(BrushMesh mesh, Vec3d by)
{
    for (BrushVertex& vertex : mesh.Vertices)
        vertex.Position = vertex.Position + by;
    return mesh;
}

Vec3d VectorOf(const JsonValue& value)
{
    const auto& array = value.AsArray();
    return Vec3d(static_cast<float>(array[0].AsNumber()), static_cast<float>(array[1].AsNumber()),
                 static_cast<float>(array[2].AsNumber()));
}
} // namespace

TEST_F(TriggerVolumeCookTest, ATriggerVolumeCooksToItsEntityWithAFittedSensorAndNoGeometry)
{
    (void)Doc.GetScene().CreateBrush(Vec3d{ 0, -0.5, 0 }, Vec3d{ 8, 0.5, 8 });
    Transform3f transform = Transform3f::Identity();
    transform.Position = Vec3d(2.0f, 0.0f, 3.0f);
    transform.Rotation = Quatf::FromAxisAngle(Vec3d(0, 1, 0), std::numbers::pi_v<float> / 3);
    transform.Scale = Vec3d(2.0f, 1.0f, 1.0f);
    // Drawn off its origin: the box sits a quarter metre up, as a floor pad does.
    const EntityId pad = TriggerVolume(transform, Shifted(BrushOps::MakeBox(Vec3d(1.0f, 0.25f, 0.5f)), Vec3d(0, 0.25f, 0)),
                                       "launch pad");

    std::string error;
    const std::optional<DocumentCookInput> input = Cook(&error);
    ASSERT_TRUE(input.has_value()) << error;
    EXPECT_EQ(input->Snapshot().Brushes.Render.size(), 1u) << "the trigger volume was cooked as geometry";

    const JsonValue* cooked = CookedEntity(*input, Entities(), pad);
    ASSERT_NE(cooked, nullptr) << "the trigger volume's entity did not reach the level";
    const JsonValue& components = *cooked->Find("components");
    for (const char* editorOnly : { "brush", "volume", "volume_sensor", "name" })
        EXPECT_EQ(components.Find(editorOnly), nullptr) << editorOnly;

    const JsonValue* responses = components.Find("responses");
    ASSERT_NE(responses, nullptr);
    ASSERT_NE(responses->Find("bindings"), nullptr);
    EXPECT_EQ(JsonStringify(*responses->Find("bindings")), JsonStringify(*JsonParse(BindingsText())));

    const JsonValue* collider = components.Find("collider");
    ASSERT_NE(collider, nullptr);
    EXPECT_TRUE(collider->Find("is_trigger")->AsBool());
    const JsonValue& shape = *collider->Find("shape");
    EXPECT_EQ(shape.Find("type")->AsString(), "box");
    // The box is in the entity's own frame; the body applies its scale, turn and
    // position, so the scale is not in the box twice.
    const Vec3d half = VectorOf(*shape.Find("half_extents"));
    EXPECT_NEAR(half.X, 1.0f, 1e-4f);
    EXPECT_NEAR(half.Y, 0.25f, 1e-4f);
    EXPECT_NEAR(half.Z, 0.5f, 1e-4f);
    const Vec3d centre = VectorOf(*shape.Find("center"));
    EXPECT_NEAR(centre.X, 0.0f, 1e-4f);
    EXPECT_NEAR(centre.Y, 0.25f, 1e-4f);
    EXPECT_NEAR(centre.Z, 0.0f, 1e-4f);
}

TEST_F(TriggerVolumeCookTest, ASensorFilterReachesTheLevelByTagName)
{
    const EntityId pad = TriggerVolume(Transform3f::Identity(), BrushOps::MakeBox(Vec3d(1, 1, 1)), "foe plate");
    GameplayTagRegistry& tags = Entities().GetResource<GameplayTagRegistry>();
    Entities().AddComponent(pad, SensorFilter{ .Only = *tags.RegisterTag("Side.Foe"),
                                               .Except = *tags.RegisterTag("State.Down") });
    std::string error;
    const std::optional<DocumentCookInput> input = Cook(&error);
    ASSERT_TRUE(input.has_value()) << error;
    const JsonValue* cooked = CookedEntity(*input, Entities(), pad);
    ASSERT_NE(cooked, nullptr);
    const JsonValue* filter = cooked->Find("components")->Find("SensorFilter");
    ASSERT_NE(filter, nullptr);
    EXPECT_EQ(JsonStringify(*filter), JsonStringify(*JsonParse(R"({"only": "Side.Foe", "except": "State.Down"})")));
}

TEST_F(TriggerVolumeCookTest, ASensorFilterOnSomethingSolidIsWarnedOfByName)
{
    const EntityId crate = Doc.GetScene().CreateEntity(Vec3d::Zero());
    Entities().AddComponent(crate, Collider{});
    Entities().AddComponent(crate, SensorFilter{});
    EXPECT_EQ(WarningsOf("sensor.missing"), 1);
    Entities().TryGet<Collider>(crate)->IsTrigger = true;
    EXPECT_EQ(WarningsOf("sensor.missing"), 0);
}

TEST_F(TriggerVolumeCookTest, ASensorFilterOnAFluidIsWarnedOf)
{
    const EntityId pool = Doc.GetScene().CreateEntity(Vec3d::Zero());
    Entities().AddComponent(pool, Collider{ .IsTrigger = true });
    Entities().AddComponent(pool, FluidVolume{});
    Entities().AddComponent(pool, SensorFilter{});
    EXPECT_EQ(WarningsOf("sensor.filtered_fluid"), 0);
    Entities().TryGet<SensorFilter>(pool)->Except =
        *Entities().GetResource<GameplayTagRegistry>().RegisterTag("Side.Friend");
    EXPECT_EQ(WarningsOf("sensor.filtered_fluid"), 1);
}

TEST_F(TriggerVolumeCookTest, AVolumeThatIsNotABoxRefusesTheCookByName)
{
    (void)TriggerVolume(Transform3f::Identity(), BrushOps::MakeCylinder(Vec3d(1, 1, 1), 1, 8), "round trigger");
    std::string error;
    EXPECT_FALSE(Cook(&error).has_value());
    EXPECT_NE(error.find("round trigger"), std::string::npos) << error;
    EXPECT_NE(error.find("box"), std::string::npos) << error;
}

TEST_F(TriggerVolumeCookTest, AVolumeWithoutASensorStaysAir)
{
    const EntityId room = Doc.GetScene().CreateBrush(Vec3d{ 0, 1.5, 0 }, Vec3d{ 4, 1.5, 4 });
    Entities().AddComponent(room, BrushVolume{});
    const std::optional<DocumentCookInput> input = Cook();
    ASSERT_TRUE(input.has_value());
    EXPECT_EQ(CookedEntity(*input, Entities(), room), nullptr);
    EXPECT_TRUE(input->Snapshot().Brushes.Render.empty());
}

TEST_F(TriggerVolumeCookTest, AResizedTriggerVolumeCooksItsNewBox)
{
    const EntityId pad = TriggerVolume(Transform3f::Identity(), BrushOps::MakeBox(Vec3d(1.0f, 1.0f, 1.0f)), "pad");
    Doc.GetScene().SetBrushHalfExtents(pad, Vec3d(3.0f, 0.5f, 2.0f));

    const std::optional<DocumentCookInput> input = Cook();
    ASSERT_TRUE(input.has_value());
    const JsonValue* cooked = CookedEntity(*input, Entities(), pad);
    ASSERT_NE(cooked, nullptr);
    const Vec3d half = VectorOf(*cooked->Find("components")->Find("collider")->Find("shape")->Find("half_extents"));
    EXPECT_NEAR(half.X, 3.0f, 1e-4f);
    EXPECT_NEAR(half.Y, 0.5f, 1e-4f);
    EXPECT_NEAR(half.Z, 2.0f, 1e-4f);
}

TEST_F(TriggerVolumeCookTest, AHiddenTriggerVolumeIsLeftOutAsAHiddenBrushIs)
{
    // Not a box: cooked, it would refuse the level, so hiding it must keep it out.
    const EntityId hidden =
        TriggerVolume(Transform3f::Identity(), BrushOps::MakeCylinder(Vec3d(1, 1, 1), 1, 8), "hidden trigger");
    Doc.GetScene().SetEntityVisible(hidden, false);
    std::string error;
    const std::optional<DocumentCookInput> input = Cook(&error);
    ASSERT_TRUE(input.has_value()) << error;
    EXPECT_EQ(CookedEntity(*input, Entities(), hidden), nullptr);
}
