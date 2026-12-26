#include "vocabulary/VerbSequenceRows.h"

#include "json/JsonObjectEdit.h"
#include "properties/EntityReferenceProperty.h"

#include <app/EngineVocabulary.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <ecs/World.h>
#include <logic/ResponseSet.h>
#include <logic/ResponsesSystem.h>
#include <logic/SensorEvents.h>
#include <logic/VerbSequenceCompiler.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <utility>

// A sequence edited as properties: what the rows show comes from the verbs'
// contracts and the producer's ports, and every edit is a new sequence that
// keeps whatever it did not touch.

namespace
{
class VerbSequenceRowsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        InstallAuthoredVocabulary(Names);
        ASSERT_TRUE(InstallEngineVocabulary(Names));
        AuthoredQueryRegistrationScope scope(*FindAuthoredQueryRegistry(Names), "test");
        const auto direction = [](std::string key) {
            DataFieldSchema field = MakeDataField(DataFieldKind::Vector, std::move(key), "Direction");
            field.VectorLength = 3;
            return field;
        };
        AuthoredQueryDefinition reach;
        reach.Name = "test.reach";
        reach.Result = AuthoredRecordRoot();
        reach.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "from", "From"));
        reach.Result.Children = { MakeDataField(DataFieldKind::Float, "distance", "Distance"),
                                  MakeDataField(DataFieldKind::Bool, "clear", "Clear"),
                                  direction("way"), direction("back") };
        (void)scope.Declare(std::move(reach));
        ASSERT_TRUE(scope.Commit());
        // A sensor volume's: the entity, then its activator.
        VerbSequenceStore::PortsFor(kResponsePorts, Names, kAuthoredEventName<SensorEntered>, PortNames, Ports);
        Vocabulary = Reading(Ports, "activator");
    }

    // What a sequence with these ports and slots may name.
    AuthoringNames Reading(std::span<const SequencePort> ports, std::string startsAt,
                           std::span<const std::string> slots = {}) const
    {
        AuthoringNames names = AuthoringNamesOf(Names, VerbSequenceNames(ports, slots));
        names.PlacedEntities = true;
        names.StartsAt = std::move(startsAt);
        return names;
    }

    JsonValue Must(std::optional<JsonValue> edited, std::source_location where = std::source_location::current())
    {
        EXPECT_TRUE(edited.has_value()) << "refused at line " << where.line();
        return edited.value_or(JsonValue());
    }

    static const PropertyNode* Find(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
        {
            if (node.Key == key)
                return &node;
            if (const PropertyNode* child = Find(node.Children, key))
                return child;
        }
        return nullptr;
    }

    World Names;
    std::vector<std::string> PortNames;
    std::vector<SequencePort> Ports;
    AuthoringNames Vocabulary;
};
} // namespace

TEST_F(VerbSequenceRowsTest, ALaunchIsAddedAimedAtTheActivatorAndGivenADirectionInTheVolumesFrame)
{
    JsonValue sequence = EmptyVerbSequence();
    const std::vector<PropertyNode> empty = VerbSequenceRows(sequence, Vocabulary, {});
    const PropertyNode* commands = Find(empty, "commands");
    ASSERT_NE(commands, nullptr);
    const auto& offered = commands->Descriptor.Verbs.front().Choices;
    EXPECT_NE(std::ranges::find(offered, "movement.launch"), offered.end());
    EXPECT_EQ(std::ranges::find(offered, "movement.burst"), offered.end()) << "a lease was offered as a command";

    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "movement.launch"));
    // The target starts at the activator, whoever caused the occurrence.
    EXPECT_EQ(JsonStringify(*sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("target")),
              R"({"port":"activator"})");
    EXPECT_EQ(JsonStringify(*sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("direction")),
              R"({"const":[0,0,1]})") << "a launch started with no way to go";

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.direction.value", "0, 0, 1"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.direction.frame", "self"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.speed.value", "14"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.direction.value", "1, 0, 0"));
    const JsonValue& direction = *sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("direction");
    EXPECT_EQ(JsonStringify(direction), R"({"const":[1,0,0],"frame":"self"})")
        << "retyping the direction dropped the frame it is given in";

    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    const PropertyNode* frame = Find(rows, "k0.arguments.direction.frame");
    ASSERT_NE(frame, nullptr);
    EXPECT_EQ(frame->Value, "self");
    EXPECT_EQ(Find(rows, "k0.arguments.speed.value")->Value, "14");
}

TEST_F(VerbSequenceRowsTest, AColorStartsWhiteRatherThanBlack)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "commands", "add", "vfx.emit"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.color.source", "Constant"));
    EXPECT_EQ(JsonStringify(*sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("color")),
              R"({"const":[1,1,1]})");
}

TEST_F(VerbSequenceRowsTest, AValueTheArgumentCannotTakeIsRefused)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "commands", "add", "movement.launch"));
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.speed.value", "fast").has_value());
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.target.value", "nowhere").has_value());
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k0.verb", "movement.burst.typo").has_value());
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k3.verb", "movement.launch").has_value());
}

// A command aimed at one placed entity names it by its persistent identity,
// through the entity-reference kind the inspector picks it with.
TEST_F(VerbSequenceRowsTest, AnArgumentFromAnEntityIsAnEntityReference)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "commands", "add", "movement.launch"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.target.source", "Entity"));
    const std::vector<PropertyNode> unsetRows = VerbSequenceRows(sequence, Vocabulary, {});
    const PropertyNode* unset = Find(unsetRows, "k0.arguments.target.value");
    ASSERT_NE(unset, nullptr);
    EXPECT_EQ(unset->Descriptor.Kind, PropertyKind::EntityReference);
    EXPECT_EQ(unset->Reading, "None");

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.target.value", "00000000000c4e57"));
    const JsonValue& target = *sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("target");
    EXPECT_EQ(JsonStringify(target), R"({"entity":"00000000000c4e57"})");
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    EXPECT_EQ(Find(rows, "k0.arguments.target.value")->Value, "00000000000c4e57");
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.target.value", "nowhere").has_value())
        << "text that is no persistent identity was taken";

    // An empty identity is refused at run time, so a target the launch requires is never cleared.
    const PropertyNode* picked = Find(rows, "k0.arguments.target.value");
    EXPECT_TRUE(std::ranges::none_of(picked->Descriptor.Verbs,
                                     [](const PropertyVerb& verb) { return verb.Id == EntityReferenceVerbs::Clear; }));
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.target.value", "").has_value());
}

TEST_F(VerbSequenceRowsTest, CommandsReorderAndAChangedVerbKeepsWhatItStillTakes)
{
    JsonValue sequence = EmptyVerbSequence();
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "movement.launch"));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "responses.disable"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k1.on_failure", "Stop"));
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    const PropertyNode* second = Find(rows, "k1");
    ASSERT_NE(second, nullptr);
    const auto up = std::ranges::find(second->Descriptor.Verbs, std::string_view("up"), &PropertyVerb::Id);
    ASSERT_NE(up, second->Descriptor.Verbs.end());
    EXPECT_EQ(up->Label, "Move earlier") << "named as every list's move is";
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k1", "up", ""));
    const auto& commands = sequence.Find("commands")->AsArray();
    ASSERT_EQ(commands.size(), 2u);
    EXPECT_EQ(commands[0].Find("verb")->AsString(), "responses.disable");
    EXPECT_EQ(commands[0].Find("on_failure")->AsString(), "stop");

    // responses.disable's arguments are the entity and a binding; switching to
    // launch keeps no argument launch does not take, and starts the ones it requires.
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.verb", "movement.launch"));
    const JsonValue& arguments = *sequence.Find("commands")->AsArray()[0].Find("arguments");
    EXPECT_EQ(arguments.Find("entity"), nullptr);
    EXPECT_NE(arguments.Find("target"), nullptr);

    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k1", "remove", ""));
    EXPECT_EQ(sequence.Find("commands")->AsArray().size(), 1u);
}

TEST_F(VerbSequenceRowsTest, AnActivatorFilterIsAnEntityCondition)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "conditions", "add",
                                                "Entity has\xE2\x80\xA6"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "c0.has", "sencha.character_movement, sencha.ability_grants"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "c0.tags.none", "State.Dead"));
    EXPECT_EQ(JsonStringify(sequence.Find("conditions")->AsArray()[0]),
              R"({"entity":"activator","has":["sencha.character_movement","sencha.ability_grants"],"tags":{"none":["State.Dead"]}})");
}

TEST_F(VerbSequenceRowsTest, WhatTheRowsDoNotTouchIsKept)
{
    const std::optional<JsonValue> authored = JsonParse(R"({"commands": [
        {"verb": "game.not_here", "arguments": {"anything": {"const": 3}}, "note": "kept"}], "conditions": []})");
    ASSERT_TRUE(authored.has_value());
    const std::vector<std::string> problems{ "a problem" };
    const std::vector<PropertyNode> rows = VerbSequenceRows(*authored, Vocabulary, problems);
    EXPECT_NE(Find(rows, "k0.verb"), nullptr) << "an undeclared verb's command was hidden";
    EXPECT_NE(Find(rows, "problem0"), nullptr);
    const JsonValue moved = Must(SetVerbSequenceValue(*authored, Vocabulary, "k0.on_failure", "Stop"));
    EXPECT_NE(moved.Find("commands")->AsArray()[0].Find("note"), nullptr);
    EXPECT_NE(moved.Find("commands")->AsArray()[0].Find("arguments")->Find("anything"), nullptr);
}

TEST_F(VerbSequenceRowsTest, AnOccurrencesTagIsConditionedOnWhereItHasATagPort)
{
    AuthoringNames tagless = Vocabulary;
    std::erase_if(tagless.Sources, [](const ReadableSource& source) { return source.Kind->Member == "query"; });
    const std::vector<PropertyNode> plain = VerbSequenceRows(EmptyVerbSequence(), tagless, {});
    const auto& choices = Find(plain, "conditions")->Descriptor.Verbs.front().Choices;
    EXPECT_EQ(std::ranges::find(choices, "Tag is\xE2\x80\xA6"), choices.end())
        << "a tag condition was offered where nothing carries a tag";

    // A struck entity's: itself, then what struck it and with what.
    const std::array<SequencePort, 3> struck = { {
        { "self", DataFieldKind::Entity },
        { "instigator", DataFieldKind::Entity },
        { "attack", DataFieldKind::GameplayTag },
    } };
    const AuthoringNames vocabulary = Reading(struck, "instigator");
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), vocabulary, "conditions", "add", "Tag is\xE2\x80\xA6"));
    sequence = Must(SetVerbSequenceValue(sequence, vocabulary, "c0.tags.any", "Attack.Charge, Attack.Rail"));
    EXPECT_EQ(JsonStringify(sequence.Find("conditions")->AsArray()[0]),
              R"({"tag":"attack","tags":{"any":["Attack.Charge","Attack.Rail"]}})");
    EXPECT_FALSE(SetVerbSequenceValue(sequence, vocabulary, "c0.tag", "instigator").has_value())
        << "an entity port was accepted as a tag";

    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, vocabulary, {});
    ASSERT_NE(Find(rows, "c0.tag"), nullptr);
    EXPECT_EQ(Find(rows, "c0.tag")->Value, "attack");
}

TEST_F(VerbSequenceRowsTest, AReasonIsPickedFromItsChoicesAndANumberIsBoundedBothWays)
{
    const std::vector<DataEnumChoice> reasons{ { "dropped", "Dropped", {} }, { "torn", "Torn away", {} } };
    const std::array<SequencePort, 3> parted = { {
        { .Name = "self", .Kind = DataFieldKind::Entity },
        { .Name = "reason", .Kind = DataFieldKind::Enum, .Choices = reasons },
        { .Name = "distance", .Kind = DataFieldKind::Float },
    } };
    const AuthoringNames vocabulary = Reading(parted, "self");
    const auto condition = [](const JsonValue& sequence) {
        return JsonStringify(sequence.Find("conditions")->AsArray()[0]);
    };

    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), vocabulary, "conditions", "add", "Value is\xE2\x80\xA6"));
    EXPECT_EQ(condition(sequence), R"({"value":{"port":"reason"},"equals":{"const":"dropped"}})");
    std::vector<PropertyNode> rows = VerbSequenceRows(sequence, vocabulary, {});
    ASSERT_NE(Find(rows, "c0.is.equals.value"), nullptr);
    EXPECT_EQ(Find(rows, "c0.is.equals.value")->Descriptor.Choices, (std::vector<std::string>{ "dropped", "torn" }));
    EXPECT_EQ(Find(rows, "c0.is.equals.compare")->Descriptor.Choices,
              (std::vector<std::string>{ "Equal to", "Not equal to" }))
        << "a choice was offered as more or less than another";
    sequence = Must(SetVerbSequenceValue(sequence, vocabulary, "c0.is.equals.value", "torn"));
    sequence = Must(SetVerbSequenceValue(sequence, vocabulary, "c0.is.equals.compare", "Not equal to"));
    EXPECT_EQ(condition(sequence), R"({"value":{"port":"reason"},"not_equals":{"const":"torn"}})");

    sequence = Must(SetVerbSequenceValue(sequence, vocabulary, "c0.value", "distance"));
    EXPECT_EQ(condition(sequence), R"({"value":{"port":"distance"},"at_least":{"const":0}})")
        << "a comparison with a reason was kept for a number";
    sequence = Must(ActOnVerbSequence(sequence, vocabulary, "c0", "add", "Below"));
    sequence = Must(SetVerbSequenceValue(sequence, vocabulary, "c0.is.below.value", "6"));
    sequence = Must(ActOnVerbSequence(sequence, vocabulary, "c0.is.at_least", "remove", ""));
    EXPECT_EQ(condition(sequence), R"({"value":{"port":"distance"},"below":{"const":6}})");
    EXPECT_FALSE(ActOnVerbSequence(sequence, vocabulary, "c0.is.below", "remove", "").has_value())
        << "a value was left compared with nothing";
}

TEST_F(VerbSequenceRowsTest, ConditionsGroupWithinEachOtherAndAreEditedWhereTheyStand)
{
    constexpr std::string_view kAny = "Any of\xE2\x80\xA6";
    constexpr std::string_view kNot = "Not\xE2\x80\xA6";
    constexpr std::string_view kEntity = "Entity has\xE2\x80\xA6";
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "conditions", "add", kAny));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0", "add", kEntity));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0", "add", kNot));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0.c1", "add", kEntity));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "c0.c1.c0.has", "sencha.held"));
    EXPECT_EQ(JsonStringify(*sequence.Find("conditions")),
              R"([{"any":[{"entity":"activator","has":[]},{"not":{"entity":"activator","has":["sencha.held"]}}]}])");
    EXPECT_FALSE(ActOnVerbSequence(sequence, Vocabulary, "c0.c1", "add", kEntity).has_value())
        << "a \"not\" took a second condition";

    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    ASSERT_NE(Find(rows, "c0.c1.c0.has"), nullptr);
    EXPECT_EQ(Find(rows, "c0.c1.c0.has")->Value, "sencha.held");

    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0.c1", "up", ""));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0.c0.c0", "remove", ""));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "c0.c1", "remove", ""));
    EXPECT_EQ(JsonStringify(*sequence.Find("conditions")), R"([{"any":[{"not":{}}]}])");
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "c0.c4.has", "x").has_value());
}

TEST_F(VerbSequenceRowsTest, NoGroupIsOfferedWhereItCouldNotBeRead)
{
    constexpr std::string_view kNot = "Not\xE2\x80\xA6";
    JsonValue sequence = EmptyVerbSequence();
    std::string key = "conditions";
    for (std::size_t depth = 0; depth + 1 < kAuthoredConditionDepth; ++depth)
    {
        sequence = Must(ActOnVerbSequence(sequence, Vocabulary, key, "add", kNot));
        key = depth == 0 ? "c0" : key + ".c0";
    }
    EXPECT_FALSE(ActOnVerbSequence(sequence, Vocabulary, key, "add", kNot).has_value());
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    const auto& offered = Find(rows, key)->Descriptor.Verbs.front().Choices;
    EXPECT_EQ(std::ranges::find(offered, kNot), offered.end());
}

TEST_F(VerbSequenceRowsTest, AConditionOfNoKnownKindIsShownAsWrittenAndKept)
{
    const std::optional<JsonValue> authored = JsonParse(R"({"conditions": [{"weather": "rain"}], "commands": []})");
    const std::vector<PropertyNode> rows = VerbSequenceRows(*authored, Vocabulary, {});
    ASSERT_NE(Find(rows, "c0.unknown"), nullptr);
    EXPECT_EQ(Find(rows, "c0.entity"), nullptr);
    EXPECT_FALSE(SetVerbSequenceValue(*authored, Vocabulary, "c0.entity", "self").has_value());
}

TEST_F(VerbSequenceRowsTest, ANumberQueryIsConditionedOnBoundsEitherOfWhichMayBeOpen)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "conditions", "add",
                                                "navigation.remaining"));
    EXPECT_EQ(JsonStringify(*sequence.Find("conditions")->AsArray()[0].Find("require")), R"({"min":1})");

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "c0.require.max", "3"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "c0.require.min", ""));
    EXPECT_EQ(JsonStringify(*sequence.Find("conditions")->AsArray()[0].Find("require")), R"({"max":3})");
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "c0.require.max", "three").has_value());

    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    EXPECT_NE(Find(rows, "c0.require.min"), nullptr);
    EXPECT_EQ(Find(rows, "c0.expect"), nullptr) << "a number query was offered true or false";
}

TEST_F(VerbSequenceRowsTest, ACommandNamesItsResultAndALaterOneReadsIt)
{
    JsonValue sequence = EmptyVerbSequence();
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "inventory.take"));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "equipment.equip"));
    std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    ASSERT_NE(Find(rows, "k0.as"), nullptr) << "a verb that answers an entry offered no name for it";
    EXPECT_EQ(Find(rows, "k1.as"), nullptr) << "a verb that answers nothing offered a name";
    EXPECT_NE(Find(rows, "k0.verb")->Descriptor.Tooltip.find("container_full"), std::string::npos)
        << "the verb does not list the reasons it may refuse with";
    const auto& unnamed = Find(rows, "k1.arguments.entry.source")->Descriptor.Choices;
    EXPECT_EQ(std::ranges::find(unnamed, "Result of"), unnamed.end()) << "offered a result nothing named";

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.as", "taken"));
    EXPECT_EQ(sequence.Find("commands")->AsArray()[0].Find("as")->AsString(), "taken");
    rows = VerbSequenceRows(sequence, Vocabulary, {});
    EXPECT_EQ(Find(rows, "k0.as")->Value, "taken");
    const auto& named = Find(rows, "k1.arguments.entry.source")->Descriptor.Choices;
    EXPECT_NE(std::ranges::find(named, "Result of"), named.end());
    EXPECT_EQ(Find(rows, "k0.arguments.into.source")->Descriptor.Choices.size(),
              Find(rows, "k0.arguments.pickup.source")->Descriptor.Choices.size())
        << "a command was offered its own result";

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k1.arguments.entry.source", "Result of"));
    EXPECT_EQ(JsonStringify(*sequence.Find("commands")->AsArray()[1].Find("arguments")->Find("entry")),
              R"({"result":"taken"})");
    rows = VerbSequenceRows(sequence, Vocabulary, {});
    EXPECT_EQ(Find(rows, "k1.arguments.entry.value")->Value, "taken");
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k1.arguments.entry.value", "nothing").has_value());

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.as", ""));
    EXPECT_EQ(sequence.Find("commands")->AsArray()[0].Find("as"), nullptr);
    EXPECT_FALSE(SetVerbSequenceValue(sequence, Vocabulary, "k1.as", "worn").has_value());
}

TEST_F(VerbSequenceRowsTest, AnArgumentReadsAQuerysAnswerAndSaysWhatItIsAskedWith)
{
    JsonValue sequence = Must(ActOnVerbSequence(EmptyVerbSequence(), Vocabulary, "commands", "add", "movement.launch"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.speed.source", "Query"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.speed.value", "test.reach: distance"));
    const auto speed = [&sequence]() -> const JsonValue& {
        return *sequence.Find("commands")->AsArray()[0].Find("arguments")->Find("speed");
    };
    EXPECT_EQ(JsonStringify(speed()),
              R"({"query":"test.reach","member":"distance","arguments":{"from":{"port":"activator"}}})");

    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.arguments.speed.arguments.from.value", "self"));
    EXPECT_EQ(JsonStringify(speed()),
              R"({"query":"test.reach","member":"distance","arguments":{"from":{"port":"self"}}})");
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    EXPECT_EQ(Find(rows, "k0.arguments.speed.source")->Value, "Query");
    EXPECT_EQ(Find(rows, "k0.arguments.speed.value")->Value, "test.reach: distance");
    EXPECT_EQ(Find(rows, "k0.arguments.speed.arguments.from.value")->Value, "self");

    const auto& offered = Find(rows, "k0.arguments.speed.value")->Descriptor.Choices;
    EXPECT_EQ(std::ranges::find(offered, "test.reach"), offered.end()) << "a whole record was offered for a number";
    EXPECT_EQ(std::ranges::find(offered, "test.reach: clear"), offered.end()) << "true or false was offered for a number";
}

TEST_F(VerbSequenceRowsTest, WhatAValueReadsIsChangedWithoutLosingItsFrameOrScale)
{
    const std::optional<JsonValue> authored = JsonParse(R"({"commands": [{"verb": "movement.launch", "arguments": {
        "target": {"port": "activator"},
        "direction": {"query": "test.reach", "member": "way", "frame": "self", "scale": 2}}}]})");
    ASSERT_TRUE(authored.has_value());
    EXPECT_EQ(Find(VerbSequenceRows(*authored, Vocabulary, {}), "k0.arguments.direction.frame")->Value, "self");

    const JsonValue changed =
        Must(SetVerbSequenceValue(*authored, Vocabulary, "k0.arguments.direction.value", "test.reach: back"));
    const JsonValue& direction = *changed.Find("commands")->AsArray()[0].Find("arguments")->Find("direction");
    EXPECT_EQ(ReadMemberString(direction, "member"), "back");
    EXPECT_EQ(ReadMemberString(direction, "frame"), "self");
    EXPECT_NE(direction.Find("scale"), nullptr);
}

TEST_F(VerbSequenceRowsTest, WhatIsComparedIsChangedKeepingItsScaleWhileItsKindTakesOne)
{
    const std::array<SequencePort, 3> ports{ SequencePort{ .Name = "heat", .Kind = DataFieldKind::Float },
                                             SequencePort{ .Name = "cold", .Kind = DataFieldKind::Float },
                                             SequencePort{ .Name = "count", .Kind = DataFieldKind::Int } };
    Vocabulary = Reading(ports, {});
    const std::optional<JsonValue> authored =
        JsonParse(R"({"conditions": [{"value": {"port": "heat", "scale": 2}, "above": {"const": 1}}]})");
    ASSERT_TRUE(authored.has_value());
    const auto compared = [&](std::string_view with) {
        const JsonValue sequence = Must(SetVerbSequenceValue(*authored, Vocabulary, "c0.value", with));
        return JsonStringify(*sequence.Find("conditions")->AsArray()[0].Find("value"));
    };
    EXPECT_EQ(compared("cold"), R"({"port":"cold","scale":2})");
    EXPECT_EQ(compared("count"), R"({"port":"count"})") << "a whole number is not scaled";
}

TEST_F(VerbSequenceRowsTest, AWholeNumberIsOfferedToCompareWithAnyNumber)
{
    const std::array<SequencePort, 2> ports{ SequencePort{ .Name = "heat", .Kind = DataFieldKind::Float },
                                             SequencePort{ .Name = "limit", .Kind = DataFieldKind::Int } };
    Vocabulary = Reading(ports, {});
    const std::optional<JsonValue> authored =
        JsonParse(R"({"conditions": [{"value": {"port": "heat"}, "above": {"const": 1}}]})");
    ASSERT_TRUE(authored.has_value());
    const JsonValue sequence = Must(SetVerbSequenceValue(*authored, Vocabulary, "c0.is.above.source", "Port"));
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    const auto& offered = Find(rows, "c0.is.above.value")->Descriptor.Choices;
    EXPECT_NE(std::ranges::find(offered, "limit"), offered.end());
}

TEST_F(VerbSequenceRowsTest, WhatIsDoneWhenAVerbRefusesIsAListOfItsOwnForEachReason)
{
    JsonValue sequence = EmptyVerbSequence();
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "commands", "add", "inventory.take"));
    const std::vector<PropertyNode> rows = VerbSequenceRows(sequence, Vocabulary, {});
    ASSERT_NE(Find(rows, "k0.on_refused.container_full"), nullptr);
    EXPECT_NE(Find(rows, "k0.on_refused.*"), nullptr) << "and one for any other reason";

    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k0.on_refused.container_full", "add", "movement.launch"));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k0.on_refused.container_full", "add", "responses.disable"));
    sequence = Must(SetVerbSequenceValue(sequence, Vocabulary, "k0.on_refused.container_full.k1.on_failure", "Stop"));
    const JsonValue& command = sequence.Find("commands")->AsArray()[0];
    const JsonValue::Array& full = command.Find("on_refused")->Find("container_full")->AsArray();
    ASSERT_EQ(full.size(), 2u);
    EXPECT_EQ(full[1].Find("on_failure")->AsString(), "stop");

    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k0.on_refused.container_full.k1", "remove", {}));
    sequence = Must(ActOnVerbSequence(sequence, Vocabulary, "k0.on_refused.container_full.k0", "remove", {}));
    EXPECT_EQ(sequence.Find("commands")->AsArray()[0].Find("on_refused"), nullptr) << "nothing left to do";
    EXPECT_FALSE(ActOnVerbSequence(sequence, Vocabulary, "k0.on_refused.rained_off", "add", "movement.launch").has_value());
}
