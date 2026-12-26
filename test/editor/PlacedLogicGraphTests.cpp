// What a placed graph is given: an entity in each slot it asks for, and a value for each thing it
// lets a placement set.

#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "document/EntityNameComponent.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/json/JsonParser.h>
#include <logic/EntitySlots.h>
#include <logic/graph/LogicGraph.h>
#include <physics/components/Collider.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kAmbush = R"({
    "parameters": [{ "key": "delay", "default": 2.0 }, { "key": "waves", "label": "Waves", "units": "groups",
                      "default": 3, "min": 1, "max": 5, "whole": true }],
    "slots": [{ "key": "gate", "label": "Gate", "component": "sencha.physics.collider" },
              { "key": "guards", "label": "Guards", "most": 2, "optional": true },
              { "key": "relic", "component": "test.never_registered", "optional": true },
              { "key": "slot", "label": "Spare", "optional": true }],
    "states": [{ "key": "waiting" }] })";

// A base, so that the level lets go of the graph before the graph goes.
class AmbushGraph
{
protected:
    AmbushGraph()
    {
        const std::optional<JsonValue> data = JsonParse(kAmbush);
        EXPECT_TRUE(data.has_value());
        DataAssetCompileResult read = Assets.DataTypes.Find(kLogicGraphType)->Compile(*data);
        EXPECT_NE(read.Value, nullptr) << read.Error;
        Graph = Assets.DataAssets.Register("asset://graphs/ambush.sdata", std::string(kLogicGraphType), read.Value);
    }

    LoggingProvider AssetLogging;
    RuntimeAssets Assets{ AssetLogging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{} };
    DataAssetHandle Graph;
};

class PlacedLogicGraphTest : protected AmbushGraph, public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Workspace.World.SetAssetEnvironment(Assets);
        Director = Named("Director");
        Entities().AddComponent<LogicGraph>(Director, { .Graph = Graph });
        SelectEntity(Director);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }

    EntityId Named(const std::string& name)
    {
        const EntityId entity = Scene().CreateEntity(Vec3d::Zero());
        Entities().TryGet<EntityNameComponent>(entity)->Value = InlineString<64>(name);
        return entity;
    }
    EntityId Solid(const std::string& name)
    {
        const EntityId entity = Named(name);
        Entities().AddComponent<Collider>(entity, {});
        return entity;
    }
    std::string IdOf(EntityId entity) { return PersistentEntityIdToString(Scene().PersistentIdOf(entity)); }

    std::optional<PropertyNode> Row(std::string_view key)
    {
        const std::vector<PropertyNode> nodes = Rows.Nodes();
        const PropertyNode* found = FindProperty(nodes, key);
        return found != nullptr ? std::optional(*found) : std::nullopt;
    }
    std::vector<std::string> In(std::string_view slot)
    {
        std::vector<std::string> ids;
        if (const EntitySlot* found = FindEntitySlot(EntitySlotsOf(Entities(), Director), slot))
            for (const PersistableRef& entity : found->Entities)
                ids.push_back(PersistentEntityIdToString(entity.Target));
        return ids;
    }
    bool Offers(std::string_view key, EntityId entity)
    {
        const std::vector<EntityReferenceChoice> choices = Rows.ReferenceChoices(key);
        return std::ranges::find(choices, IdOf(entity), &EntityReferenceChoice::Value) != choices.end();
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    EntityId Director;
};
} // namespace

TEST_F(PlacedLogicGraphTest, AGraphBringsSomewhereToFillItsSlots)
{
    EXPECT_TRUE(Entities().HasComponent<EntitySlots>(Director));
    ASSERT_TRUE(Row("EntitySlots:slots.gate.0").has_value());
    EXPECT_EQ(Row("EntitySlots:slots.gate.0")->Descriptor.Label, "Gate");
    EXPECT_EQ(Row("EntitySlots:slots.gate.0")->Reading, "Needs an entity");
    EXPECT_EQ(Row("EntitySlots:slots.guards.0")->Reading, "Nothing") << "one it may go without";
}

TEST_F(PlacedLogicGraphTest, ASlotTakesOnlyWhatHasTheComponentItAsksFor)
{
    const EntityId gate = Solid("Gate");
    const EntityId note = Named("Note");
    constexpr std::string_view kGate = "EntitySlots:slots.gate.0";
    EXPECT_TRUE(Offers(kGate, gate));
    EXPECT_FALSE(Offers(kGate, note));
    EXPECT_EQ(Rows.CommitEdit(kGate, IdOf(note)), PropertyEditResult::Refused);
    ASSERT_EQ(Rows.CommitEdit(kGate, IdOf(gate)), PropertyEditResult::Applied);
    EXPECT_EQ(In("gate"), std::vector{ IdOf(gate) });
    ASSERT_EQ(Rows.Act(kGate, EntityReferenceVerbs::Clear, {}), PropertyEditResult::Applied);
    EXPECT_TRUE(EntitySlotsOf(Entities(), Director).empty()) << "a slot with nothing in it is not kept";
    Commands.Undo();
    EXPECT_EQ(In("gate"), std::vector{ IdOf(gate) });
}

TEST_F(PlacedLogicGraphTest, ASlotMadeByHandTakesNoNameTheGraphDeclaresThoughThatOneIsEmpty)
{
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    constexpr std::string_view kMade = "EntitySlots:slots.slot_2.name";
    ASSERT_TRUE(Row(kMade).has_value());
    EXPECT_EQ(Rows.CommitEdit(kMade, "gate"), PropertyEditResult::Refused);
    EXPECT_EQ(Rows.CommitEdit(kMade, "bell"), PropertyEditResult::Applied);
}

TEST_F(PlacedLogicGraphTest, ASlotForAComponentThatIsNotThereTakesNothing)
{
    const EntityId gate = Solid("Gate");
    EXPECT_FALSE(Offers("EntitySlots:slots.relic.0", gate));
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.relic.0", IdOf(gate)), PropertyEditResult::Refused);
}

TEST_F(PlacedLogicGraphTest, AListTakesAsManyAsItsGraphSaysInTheOrderPutThere)
{
    const EntityId one = Named("First");
    const std::string first = IdOf(one);
    const std::string second = IdOf(Named("Second"));
    const std::string third = IdOf(Named("Third"));
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.guards.0", first), PropertyEditResult::Applied);
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.guards.1", first), PropertyEditResult::Refused) << "in it already";
    EXPECT_FALSE(Offers("EntitySlots:slots.guards.1", one)) << "so it is not offered there";
    EXPECT_TRUE(Offers("EntitySlots:slots.guards.0", one));
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.guards.1", second), PropertyEditResult::Applied);
    EXPECT_FALSE(Row("EntitySlots:slots.guards.2").has_value()) << "it is full";
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.guards.2", third), PropertyEditResult::Refused);
    ASSERT_EQ(Rows.Act("EntitySlots:slots.guards.1", kMoveEarlierVerb, {}), PropertyEditResult::Applied);
    EXPECT_EQ(In("guards"), (std::vector{ second, first }));
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.guards.0", ""), PropertyEditResult::Applied);
    EXPECT_EQ(In("guards"), std::vector{ first });
}

TEST_F(PlacedLogicGraphTest, ASlotItsResponsesReadIsAddedNamedAndRemovedByHand)
{
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot_2.name", "bell"), PropertyEditResult::Applied);
    EXPECT_NE(FindEntitySlot(EntitySlotsOf(Entities(), Director), "bell"), nullptr);
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.bell.name", "Not A Key"), PropertyEditResult::Refused);
    EXPECT_FALSE(Row("EntitySlots:slots.gate.name").has_value()) << "its graph names that one";
    ASSERT_EQ(Rows.Act("EntitySlots:slots.bell", "remove", {}), PropertyEditResult::Applied);
    EXPECT_TRUE(EntitySlotsOf(Entities(), Director).empty());
}

TEST_F(PlacedLogicGraphTest, ASettingIsGivenHereAndLeftAtTheGraphsOwnWhenEmptied)
{
    const auto given = [&] { return LogicGraphSettingsOf(Entities(), *std::as_const(Entities()).TryGet<LogicGraph>(Director)).size(); };
    ASSERT_TRUE(Row("LogicGraph:settings.delay").has_value());
    ASSERT_TRUE(Row("LogicGraph:settings.waves").has_value());
    ASSERT_EQ(Rows.CommitEdit("LogicGraph:settings.delay", "0.5"), PropertyEditResult::Applied);
    EXPECT_EQ(given(), 1u);
    EXPECT_EQ(Row("LogicGraph:settings.delay")->Value, "0.5");
    EXPECT_EQ(Rows.CommitEdit("LogicGraph:settings.delay", "soon"), PropertyEditResult::Refused);
    EXPECT_EQ(Rows.CommitEdit("LogicGraph:settings.nothing", "1"), PropertyEditResult::Refused);
    ASSERT_EQ(Rows.CommitEdit("LogicGraph:settings.delay", ""), PropertyEditResult::Applied);
    EXPECT_EQ(given(), 0u);
    Commands.Undo();
    EXPECT_EQ(given(), 1u);
}

TEST_F(PlacedLogicGraphTest, ASettingIsCalledWhatTheGraphCallsItAndStopsAtItsLimits)
{
    const std::string waves = "LogicGraph:settings.waves";
    ASSERT_TRUE(Row(waves).has_value());
    EXPECT_EQ(Row(waves)->Descriptor.Label, "Waves (groups)");
    ASSERT_EQ(Rows.CommitEdit(waves, "20"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(waves)->Value, "5");
    ASSERT_EQ(Rows.CommitEdit(waves, "2.4"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(waves)->Value, "2");
}

TEST_F(PlacedLogicGraphTest, WithNoGraphThereAreOnlyTheSlotsItWasGiven)
{
    const EntityId lever = Named("Lever");
    Entities().AddComponent<EntitySlots>(lever, {});
    SelectEntity(lever);
    ASSERT_TRUE(Row("EntitySlots:slots").has_value());
    EXPECT_TRUE(Row("EntitySlots:slots")->Children.empty());
}
