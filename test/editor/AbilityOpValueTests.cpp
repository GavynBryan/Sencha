// What an op can be given in Kyusu: where a cue is, what a set writes, and each field that names another part of the
// same ability. What is offered is asked of the compiler, one choice at a time, so the two cannot differ.

#include "authoring/AbilityArguments.h"
#include "authoring/AbilityChecks.h"
#include "authoring/AbilityDefinitionAuthoring.h"
#include "authoring/AbilityPartNames.h"
#include "authoring/AbilityWorkbench.h"
#include "data/DataDocument.h"
#include "data/DataPath.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "json/JsonObjectEdit.h"
#include "properties/PropertyTree.h"
#include "../support/LooseContent.h"

#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityValueNames.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kPath = "asset://abilities/op_values.sdata";

// A local of every type but int, for which there is no room: a test that needs one gives it the float's place.
constexpr std::string_view kAbility = R"({ "type": "ability.definition", "version": 1, "data": {
    "locals": [
        { "key": "l_bool", "name": "Ready", "type": "bool" },
        { "key": "l_number", "name": "Charge", "type": "float" },
        { "key": "l_vec3", "name": "Muzzle", "type": "vec3" },
        { "key": "l_entity", "name": "Prey", "type": "entity" },
        { "key": "l_hit", "name": "Hit", "type": "hit" },
        { "key": "l_near", "name": "Near", "type": "entities" } ],
    "parameters": [ { "key": "reach", "default": 8 }, { "key": "named", "type": "string", "default_text": "a" },
                    { "key": "mode", "type": "tag" } ],
    "activation": [ { "key": "a_mode", "tags": { "all_params": [ "mode" ], "none_params": [ "mode" ] } } ],
    "costs": [
        { "key": "g_once", "name": "Shot", "when": "commit",
          "effects": [ { "data": "asset://effects/ammo_1.sdata" } ] },
        { "key": "g_pulse", "name": "Drain", "when": "commit", "repeat": "per_pulse",
          "effects": [ { "data": "asset://effects/ammo_1.sdata" } ] },
        { "key": "g_start", "name": "Upkeep", "when": "start",
          "effects": [ { "data": "asset://effects/ammo_1.sdata" } ] },
        { "key": "g_start_pulse", "name": "Odd", "when": "start", "repeat": "per_pulse",
          "effects": [ { "data": "asset://effects/ammo_1.sdata" } ] } ],
    "cooldown": { "effect": { "data": "asset://effects/charge_cooldown.sdata" },
                  "start": "on_commit", "group": "g_once" },
    "phases": [
      { "key": "p_first", "name": "Swing",
        "enter": [
          { "key": "o_ask", "op": "query", "query": "physics.trace", "into": "l_hit" },
          { "key": "o_cue", "op": "cue", "cue": "cue.impact", "targets": "l_near" },
          { "key": "o_set", "op": "set", "local": "l_number", "from": { "port": "phase.progress" } },
          { "key": "o_struck", "op": "cue", "cue": "cue.impact" },
          { "key": "o_pay", "op": "commit", "groups": [ "g_once" ] } ],
        "while": { "every": 4, "ops": [ { "key": "o_pay_pulse", "op": "commit", "groups": [ "g_pulse" ] } ] },
        "continue": [ { "key": "w_still", "hit": "l_hit" } ],
        "then": [ { "key": "t_next", "on": "release", "to": "p_second" } ] },
      { "key": "p_second", "name": "Swing", "then": [ { "key": "t_end", "on": "timeout", "ticks": 4, "to": "end" } ] } ]
} })";

// What is said of a value that is not one the field takes, rather than of what the op still lacks.
bool RefusesAValue(const AbilityDiagnostic& diagnostic)
{
    constexpr std::array<std::string_view, 10> kCodes{
        "local_type",    "local_unknown", "param_unknown", "param_type",    "port_unknown",
        "group_unknown", "cost_shape",    "commit_repeat", "phase_unknown", "past_openings_twice",
    };
    return std::ranges::find(kCodes, diagnostic.Code) != kCodes.end();
}

struct AbilityOpValueTest : testing::Test
{
    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_ability_op_values_" + std::to_string(std::random_device{}()));
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    ProjectVocabulary Vocabulary{ Assets, {} };
    DataSubtypeAuthoringRegistry Authorings;
    std::unique_ptr<AbilityWorkbench> Bench;
    std::unique_ptr<DataProperties> Fields;
    std::unique_ptr<AbilityArgumentProperties> Values;

    void SetUp() override
    {
        std::filesystem::copy(std::filesystem::path(SENCHA_REPO_ROOT) / "test/fixtures/abilities/assets", Root,
                              std::filesystem::copy_options::recursive);
        std::ofstream(Root / "abilities" / "op_values.sdata") << kAbility;
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Bench = std::make_unique<AbilityWorkbench>(Assets, Store, std::vector<std::filesystem::path>{ Root },
                                                   Vocabulary);
        (void)Authorings.Register(CreateAbilityDefinitionAuthoring(Vocabulary));
        Fields = std::make_unique<DataProperties>(Bench->Documents, [this] { return Bench->Ability(); }, &Authorings);
        Values = std::make_unique<AbilityArgumentProperties>(*Bench, std::function<void(std::string)>{});
        std::string error;
        ASSERT_TRUE(Bench->Open(kPath, error)) << error;
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Values.reset();
        Fields.reset();
        Bench.reset();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    [[nodiscard]] const JsonValue& Data() const { return *Bench->AbilityData(); }

    [[nodiscard]] std::string PathOf(std::string_view element) const
    {
        return FindAbilityElement(Data(), element)->Path;
    }

    // What the element has under `member`, as text; empty for nothing.
    [[nodiscard]] std::string Written(std::string_view element, std::string_view member) const
    {
        const JsonValue* value = FindMember(*FindDataValue(Data(), PathOf(element)), member);
        return value != nullptr ? JsonStringify(*value) : std::string{};
    }

    void Write(std::string_view element, std::string_view member, std::string_view json)
    {
        ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
            SetMember(*FindDataValue(data, PathOf(element)), member, *JsonParse(json));
            return true;
        }));
    }

    void WriteRoot(std::string_view member, std::string_view json)
    {
        ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
            SetMember(data, member, *JsonParse(json));
            return true;
        }));
    }

    [[nodiscard]] static PropertyNode Row(std::vector<PropertyNode> nodes, std::string_view key)
    {
        const PropertyNode* row = FindProperty(nodes, key);
        EXPECT_NE(row, nullptr) << key;
        return row != nullptr ? *row : PropertyNode{};
    }

    PropertyEditResult SetField(std::string_view key, std::string_view value)
    {
        return Fields->BeginEdit(key) ? Fields->CommitEdit(key, value) : PropertyEditResult::Refused;
    }

    // Whether the compiler takes `value` for that member of the op, with every guard it could ask for.
    [[nodiscard]] bool Takes(std::string_view op, std::string_view member, const JsonValue& value) const
    {
        JsonValue data = Data();
        JsonValue& written = *FindDataValue(data, PathOf(op));
        SetMember(written, member, value);
        SetMember(written, "when", *JsonParse(R"({ "key": "w_all", "all": [ { "key": "w_hit", "hit": "l_hit" } ] })"));
        std::vector<AbilityDiagnostic> found = CheckAbilityData(data, kPath, Bench->Names().Names());
        if (std::ranges::find(found, "unguarded_recipient", &AbilityDiagnostic::Code) != found.end())
        {
            JsonValue entity = *JsonParse(R"({ "key": "w_there", "entity": {} })");
            SetMember(*FindMember(entity, "entity"), "of", value);
            FindMember(*FindMember(written, "when"), "all")->AsArray().push_back(std::move(entity));
            found = CheckAbilityData(data, kPath, Bench->Names().Names());
        }
        const std::string path = std::format("{}.{}", PathOf(op), member);
        return std::ranges::none_of(found, [&](const AbilityDiagnostic& diagnostic) {
            return RefusesAValue(diagnostic) || (diagnostic.Code == "schema" && diagnostic.Path == path);
        });
    }

    // Everything an ability could read, as a file says it.
    [[nodiscard]] std::vector<JsonValue> EveryReading() const
    {
        std::vector<JsonValue> readings;
        for (const AbilityNamed<AbilityPort>& port : kAbilityPortNames)
            readings.push_back(*JsonParse(std::format(R"({{ "port": "{}" }})", port.Name)));
        for (const JsonValue& local : JsonElementsOf(FindMember(Data(), "locals")))
        {
            const std::string key = ReadMemberString(local, "key");
            readings.push_back(*JsonParse(std::format(R"({{ "local": "{}" }})", key)));
            for (const AbilityNamed<AbilityHitField>& field : kAbilityHitFieldNames)
                readings.push_back(*JsonParse(std::format(R"({{ "local": "{}", "field": "{}" }})", key, field.Name)));
        }
        for (const JsonValue& parameter : JsonElementsOf(FindMember(Data(), "parameters")))
            readings.push_back(*JsonParse(std::format(R"({{ "param": "{}" }})", ReadMemberString(parameter, "key"))));
        return readings;
    }

    [[nodiscard]] std::set<std::string> ReadingsTaken(std::string_view op, std::string_view member) const
    {
        std::set<std::string> taken;
        for (const JsonValue& reading : EveryReading())
            if (Takes(op, member, reading))
                taken.insert(JsonStringify(reading));
        return taken;
    }

    // Picks each thing the card offers for the op's own `member` in turn: what each writes. A constant is checked as
    // it is met and left out.
    std::set<std::string> ReadingsOffered(std::string_view op, std::string_view member)
    {
        // What it has now is offered whether or not it fits.
        EXPECT_TRUE(Bench->Edit([&](JsonValue& data) {
            EraseMember(*FindDataValue(data, PathOf(op)), member);
            return true;
        }));
        Bench->Select(std::string(op));
        const std::string source = std::format("op.{}.source", member);
        const std::string value = std::format("op.{}.value", member);
        std::set<std::string> offered;
        for (const std::string& from : Row(Values->Nodes(), source).Descriptor.Choices)
        {
            if (from == "Unset")
                continue;
            EXPECT_NE(Values->CommitEdit(source, from), PropertyEditResult::Refused) << from;
            if (from == "Constant")
            {
                EXPECT_TRUE(Takes(op, member, *JsonParse(Written(op, member)))) << Written(op, member);
                continue;
            }
            for (const std::string& name : Row(Values->Nodes(), value).Descriptor.Choices)
            {
                EXPECT_NE(Values->CommitEdit(value, name), PropertyEditResult::Refused) << name;
                offered.insert(Written(op, member));
            }
        }
        return offered;
    }

    [[nodiscard]] bool RefusesANamedPart(const JsonValue& data) const
    {
        return std::ranges::any_of(CheckAbilityData(data, kPath, Bench->Names().Names()),
                                   [](const AbilityDiagnostic& diagnostic) {
                                       // What a set writes is checked against its local, and is not what is asked here.
                                       return RefusesAValue(diagnostic) && !diagnostic.Path.ends_with(".from");
                                   });
    }

    [[nodiscard]] std::set<std::string> PartsTaken(const std::string& key, std::string_view list) const
    {
        std::vector<std::string> parts;
        for (const JsonValue& part : JsonElementsOf(FindMember(Data(), list)))
            parts.push_back(ReadMemberString(part, "key"));
        if (list == "phases")
            parts.emplace_back("end");
        std::set<std::string> taken;
        for (const std::string& part : parts)
        {
            JsonValue data = Data();
            *FindDataValue(data, key) = JsonValue(part);
            if (!RefusesANamedPart(data))
                taken.insert(part);
        }
        return taken;
    }

    std::set<std::string> PartsOffered(const std::string& key)
    {
        std::set<std::string> offered;
        for (const std::string& name : Row(Fields->Nodes(), key).Descriptor.Choices)
        {
            EXPECT_NE(SetField(key, name), PropertyEditResult::Refused) << name;
            offered.insert(FindDataValue(Data(), key)->AsString());
        }
        return offered;
    }

    // The path of each field that names another part, and the list that part is in.
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> NamingFields() const
    {
        return { { PathOf("o_ask") + ".into", "locals" },
                 { PathOf("o_set") + ".local", "locals" },
                 { PathOf("o_cue") + ".targets", "locals" },
                 { PathOf("w_still") + ".hit", "locals" },
                 { PathOf("t_next") + ".to", "phases" },
                 { PathOf("a_mode") + ".tags.all_params[0]", "parameters" },
                 { PathOf("a_mode") + ".tags.none_params[0]", "parameters" },
                 { PathOf("o_pay") + ".groups[0]", "costs" },
                 { PathOf("o_pay_pulse") + ".groups[0]", "costs" },
                 { "$.data.cooldown.group", "costs" } };
    }
};
}

TEST_F(AbilityOpValueTest, TheAbilityTheseStartFromNamesNothingItMayNot)
{
    EXPECT_FALSE(RefusesANamedPart(Data()));
}

TEST_F(AbilityOpValueTest, ACueIsOfferedExactlyThePlacesTheCompilerTakes)
{
    const std::set<std::string> taken = ReadingsTaken("o_cue", "at");
    EXPECT_EQ(taken, (std::set<std::string>{ R"({"port":"aim.origin"})", R"({"port":"aim.start"})",
                                             R"({"local":"l_vec3"})", R"({"local":"l_hit"})",
                                             R"({"local":"l_hit","field":"point"})" }));
    EXPECT_EQ(ReadingsOffered("o_cue", "at"), taken);
}

TEST_F(AbilityOpValueTest, ASetIsOfferedExactlyWhatItsLocalCanHold)
{
    for (const std::string_view number : { "float", "int" })
    {
        ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
            SetMember(*FindDataValue(data, "$.data.locals[1]"), "type", JsonValue(std::string(number)));
            return true;
        }));
        for (const std::string_view local : { "l_bool", "l_number", "l_vec3", "l_entity" })
        {
            SCOPED_TRACE(std::format("{} with a number that is {}", local, number));
            Write("o_set", "local", std::format(R"("{}")", local));
            const std::set<std::string> taken = ReadingsTaken("o_set", "from");
            EXPECT_FALSE(taken.empty());
            EXPECT_EQ(ReadingsOffered("o_set", "from"), taken);
        }
    }
}

TEST_F(AbilityOpValueTest, ChoosingWhereACueIsGivenIsOneStep)
{
    Write("o_cue", "targets", R"("l_near")");
    Bench->Select("o_cue");
    const PropertyNode where = Row(Values->Nodes(), "op.at");
    EXPECT_EQ(where.Descriptor.Label, "Where");
    EXPECT_EQ(Row(Values->Nodes(), "op.at.source").Value, "Unset");
    EXPECT_EQ(Row(Values->Nodes(), "op.now").Value, "At each of Near") << "what unset means for this one";

    ASSERT_EQ(Values->CommitEdit("op.at.source", "Port"), PropertyEditResult::Applied);
    ASSERT_EQ(Values->CommitEdit("op.at.value", "aim.start"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "at"), R"({"port":"aim.start"})");
    EXPECT_EQ(Row(Values->Nodes(), "op.at.value").Value, "aim.start");
    EXPECT_EQ(FindProperty(Values->Nodes(), "op.now"), nullptr);
    Sources.Undo();
    EXPECT_EQ(Written("o_cue", "at"), R"({"port":"aim.origin"})") << "the first place there is, which Port began at";
    Sources.Undo();
    EXPECT_EQ(Written("o_cue", "at"), "");
    Sources.Redo();
    Sources.Redo();
    EXPECT_EQ(Written("o_cue", "at"), R"({"port":"aim.start"})");

    ASSERT_EQ(Values->CommitEdit("op.at.source", "Unset"), PropertyEditResult::Applied);
    EXPECT_EQ(FindMember(*FindDataValue(Data(), PathOf("o_cue")), "at"), nullptr);
    Bench->Select("o_struck");
    EXPECT_EQ(Row(Values->Nodes(), "op.now").Value, "On the actor, with no point of its own");
}

TEST_F(AbilityOpValueTest, AConstantPlaceIsTypedAndARefusedOneChangesNothing)
{
    Bench->Select("o_cue");
    ASSERT_EQ(Values->CommitEdit("op.at.source", "Constant"), PropertyEditResult::Applied);
    ASSERT_EQ(Values->CommitEdit("op.at.value", "1, 2, 3"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "at"), R"({"const":[1,2,3]})");
    EXPECT_EQ(Values->CommitEdit("op.at.value", "over there"), PropertyEditResult::Refused);
    EXPECT_EQ(Values->CommitEdit("op.at.source", "Parameter"), PropertyEditResult::Refused)
        << "no parameter is a place";
    EXPECT_EQ(Written("o_cue", "at"), R"({"const":[1,2,3]})");
}

TEST_F(AbilityOpValueTest, APlaceNobodyOffersIsShownAndKeptUntilChanged)
{
    Write("o_cue", "at", R"({ "port": "aim.direction" })");
    Bench->Select("o_cue");
    EXPECT_EQ(Row(Values->Nodes(), "op.at.source").Value, "Port");
    EXPECT_EQ(Row(Values->Nodes(), "op.at.value").Value, "aim.direction");
    EXPECT_EQ(Values->CommitEdit("op.at.source", "Port"), PropertyEditResult::Unchanged);
    EXPECT_EQ(Written("o_cue", "at"), R"({"port":"aim.direction"})");

    Write("o_cue", "at", R"({ "local": "l_gone" })");
    EXPECT_EQ(Row(Values->Nodes(), "op.at.value").Value, "l_gone");
    EXPECT_EQ(Values->CommitEdit("op.at.value", "Muzzle"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "at"), R"({"local":"l_vec3"})");
}

TEST_F(AbilityOpValueTest, ASetSaysToPickItsLocalFirst)
{
    for (const std::string_view none : { R"("")", R"("l_hit")" })
    {
        Write("o_set", "local", none);
        Bench->Select("o_set");
        const std::vector<PropertyNode> nodes = Values->Nodes();
        ASSERT_EQ(nodes.size(), 1u);
        EXPECT_EQ(nodes.front().Descriptor.Label, "Set to");
        EXPECT_EQ(nodes.front().Value, "Pick the local it sets first.");
        EXPECT_EQ(Written("o_set", "from"), R"({"port":"phase.progress"})");
    }
}

TEST_F(AbilityOpValueTest, AnArgumentIsOfferedTheTargetOnlyByAnOpThatHasTargets)
{
    ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
        *FindDataValue(data, PathOf("o_struck")) = *JsonParse(R"({ "key": "o_struck", "op": "invoke",
            "verb": "entity.destroy", "arguments": { "entity": { "port": "actor" } } })");
        return true;
    }));
    Bench->Select("o_struck");
    const auto offers = [&] {
        const std::vector<std::string> ports = Row(Values->Nodes(), "arguments.entity.value").Descriptor.Choices;
        return std::ranges::find(ports, "target") != ports.end();
    };
    EXPECT_FALSE(offers());
    Write("o_struck", "targets", R"("l_near")");
    EXPECT_TRUE(offers());
}

TEST_F(AbilityOpValueTest, AFieldThatNamesAPartIsOfferedExactlyThoseTheCompilerTakes)
{
    for (const auto& [key, list] : NamingFields())
    {
        SCOPED_TRACE(key);
        const std::set<std::string> taken = PartsTaken(key, list);
        EXPECT_FALSE(taken.empty());
        EXPECT_EQ(PartsOffered(key), taken);
        EXPECT_FALSE(RefusesANamedPart(Data()));
    }
}

TEST_F(AbilityOpValueTest, AQuerysAnswerIsOfferedTheLocalsThatCanHoldIt)
{
    const std::string into = PathOf("o_ask") + ".into";
    constexpr std::array<std::pair<const char*, const char*>, 7> kAnswers{ {
        { "carry.carrying", "Ready" },
        { "inventory.count", "Charge" },
        { "attribute.value", "Charge" },
        { "physics.ray_end", "Muzzle" },
        { "inventory.entry", "Prey" },
        { "physics.trace", "Hit" },
        { "physics.overlap", "Near" },
    } };
    for (const auto& [query, local] : kAnswers)
    {
        SCOPED_TRACE(query);
        Write("o_ask", "query", std::format(R"("{}")", query));
        Write("o_ask", "into", R"("")");
        const std::set<std::string> taken = PartsTaken(into, "locals");
        EXPECT_EQ(Row(Fields->Nodes(), into).Descriptor.Choices, (std::vector<std::string>{ local, "" }))
            << "and what it says now, which is nothing";
        ASSERT_EQ(SetField(into, local), PropertyEditResult::Applied);
        EXPECT_EQ(taken, std::set<std::string>{ FindDataValue(Data(), into)->AsString() });
    }
}

TEST_F(AbilityOpValueTest, APartIsPickedByNameInOneStepAndOneThatIsGoneIsKept)
{
    const std::string targets = PathOf("o_cue") + ".targets";
    EXPECT_EQ(Row(Fields->Nodes(), targets).Value, "Near");
    EXPECT_EQ(Row(Fields->Nodes(), targets).Descriptor.Kind, PropertyKind::Choice);

    Write("o_cue", "targets", R"("l_gone")");
    EXPECT_EQ(Row(Fields->Nodes(), targets).Value, "l_gone");
    EXPECT_EQ(SetField(targets, "l_gone"), PropertyEditResult::Unchanged);
    EXPECT_EQ(SetField(targets, "Hit"), PropertyEditResult::Refused) << "a hit is no list of entities";
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_gone")");
    ASSERT_EQ(SetField(targets, "Near"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_near")");
    Sources.Undo();
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_gone")");
    Sources.Redo();
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_near")");

    Write("o_cue", "targets", R"("l_gone")");
    ASSERT_TRUE(Fields->BeginEdit(targets));
    EXPECT_EQ(Fields->PreviewEdit(targets, "Near"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_near")");
    Fields->CancelEdit(targets);
    EXPECT_EQ(Written("o_cue", "targets"), R"("l_gone")");
    EXPECT_EQ(Fields->Act(targets, "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Written("o_cue", "targets"), "");
}

TEST_F(AbilityOpValueTest, TwoPartsOfOneNameAreToldApart)
{
    const std::string to = PathOf("t_next") + ".to";
    EXPECT_EQ(Row(Fields->Nodes(), to).Value, "Swing (p_second)");
    EXPECT_EQ(Row(Fields->Nodes(), to).Descriptor.Choices,
              (std::vector<std::string>{ "Swing (p_first)", "Swing (p_second)", "End the ability" }));
    ASSERT_EQ(SetField(to, "End the ability"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("t_next", "to"), R"("end")");
    EXPECT_EQ(Row(Fields->Nodes(), PathOf("t_end") + ".to").Value, "End the ability");
}

TEST_F(AbilityOpValueTest, APhaseCalledLikeTheEndIsToldApartFromIt)
{
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(*FindDataValue(data, "$.data.phases[0]"), "name", JsonValue("End the ability"));
        return true;
    }));
    const std::string to = PathOf("t_next") + ".to";
    ASSERT_EQ(SetField(to, "End the ability"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("t_next", "to"), R"("end")");
    ASSERT_EQ(SetField(to, "End the ability (p_first)"), PropertyEditResult::Applied);
    EXPECT_EQ(Written("t_next", "to"), R"("p_first")");
}

TEST_F(AbilityOpValueTest, AFieldWithNothingToNameSaysSo)
{
    const std::vector<std::pair<std::string, std::string>> fields = NamingFields();
    for (const std::string_view list : { "locals", "parameters", "costs" })
        WriteRoot(list, "[]");
    const std::vector<PropertyNode> nodes = Fields->Nodes();
    for (const auto& [key, list] : fields)
    {
        if (list == "phases")
            continue;
        SCOPED_TRACE(key);
        const std::vector<std::string> onlyWhatItSaysNow{ FindDataValue(Data(), key)->AsString() };
        EXPECT_EQ(Row(nodes, key).Descriptor.Choices, onlyWhatItSaysNow);
        EXPECT_EQ(Row(nodes, key + "!none").Descriptor.Label, "Nothing to pick");
        EXPECT_TRUE(Row(nodes, key + "!none").Value.starts_with("No ")) << Row(nodes, key + "!none").Value;
    }
}

// All but its guard (docs/deferred.md, "Rows for every condition of an ability").
TEST_F(AbilityOpValueTest, WhateverAnOpMayHaveIsOnItsCard)
{
    const DataSchema* schema = Store.SchemaOf(*Bench->Ability());
    ASSERT_NE(schema, nullptr);
    const DataFieldSchema& phase = *DataFieldElement(*FindChild(schema->Root, "phases"));
    const DataFieldSchema& op = *DataFieldElement(*FindChild(phase, "enter"));
    for (const std::string element : { "o_ask", "o_cue", "o_set", "o_pay" })
    {
        const AbilityOpKind kind = *AbilityOpKindOf(*FindDataValue(Data(), PathOf(element)));
        Bench->Select(element);
        for (const std::string_view member : AbilityOpMembers(kind))
        {
            const std::vector<PropertyNode> given = Values->Nodes();
            EXPECT_TRUE(member == "when" || FindChild(op, member) != nullptr || FindProperty(given, member) != nullptr
                        || FindProperty(given, std::format("op.{}", member)) != nullptr)
                << element << " " << member;
        }
    }
}

TEST_F(AbilityOpValueTest, AnOpIsOfferedOnlyTheFieldsOfItsKind)
{
    const auto offered = [&](std::string_view element) {
        for (const PropertyVerb& verb : Row(Fields->Nodes(), PathOf(element)).Descriptor.Verbs)
            if (verb.Id == "add")
                return verb.Choices;
        return std::vector<std::string>{};
    };
    EXPECT_EQ(offered("o_struck"), std::vector<std::string>{ "Targets" });
    EXPECT_EQ(offered("o_pay"), std::vector<std::string>{ "If refused" });
    EXPECT_EQ(offered("o_set"), std::vector<std::string>{}) << "it has all it may";
    ASSERT_EQ(Fields->Act(PathOf("o_pay"), "add", "If refused"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(Fields->Nodes(), PathOf("o_pay") + ".on_fail").Value, "End the ability");
}
