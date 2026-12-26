// An ability's elements are found and edited by key: a selection survives
// reordering, a deleted phase leaves no transition pointing nowhere, a copy keys
// everything inside it afresh, and every recipe is an ability that compiles.

#include "authoring/AbilityChecks.h"
#include "authoring/AbilityDocumentEdits.h"
#include "authoring/AbilityElements.h"
#include "authoring/AbilityRecipes.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"
#include "vocabulary/VocabularyCatalog.h"

#include <core/assets/LooseFile.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinitionData.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

namespace
{
constexpr std::string_view kCharge = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "locals": [ { "key": "l_charge", "name": "Charge", "type": "float" } ],
    "phases": [
      { "key": "p_charge", "name": "Charge",
        "exit": [ { "key": "o_capture", "op": "set", "local": "l_charge", "from": { "port": "phase.progress" } } ],
        "then": [
          { "key": "t_fire", "on": "release", "when": { "key": "w_min", "phase_ticks": { "at_least": 6 } }, "to": "p_fire" },
          { "key": "t_early", "on": "release", "to": "p_recover" } ] },
      { "key": "p_fire", "name": "Fire",
        "enter": [ { "key": "o_mark", "op": "invoke", "verb": "effect.apply" } ],
        "then": [ { "key": "t_recover", "to": "p_recover" } ] },
      { "key": "p_recover", "name": "Recover", "then": [ { "key": "t_done", "on": "timeout", "ticks": 20, "to": "end" } ] } ] })";

JsonValue Charge()
{
    return *JsonParse(kCharge);
}

std::vector<std::string> PhaseKeys(const JsonValue& data)
{
    std::vector<std::string> keys;
    for (const JsonValue& phase : FindMember(data, "phases")->AsArray())
        keys.push_back(ReadMemberString(phase, "key"));
    return keys;
}

std::string TransitionTo(const JsonValue& data, std::string_view key)
{
    const std::optional<AbilityElement> element = FindAbilityElement(data, key);
    return element ? ReadMemberString(*FindDataValue(data, element->Path), "to") : std::string{};
}
}

TEST(AbilityElements, EveryKeyedElementIsFoundWithWhereItSits)
{
    const JsonValue data = Charge();
    const std::optional<AbilityElement> guard = FindAbilityElement(data, "w_min");
    ASSERT_TRUE(guard);
    EXPECT_EQ(guard->Kind, AbilityElementKind::Condition);
    EXPECT_EQ(guard->Path, "$.data.phases[0].then[0].when");
    EXPECT_EQ(guard->Phase, "p_charge");
    const std::optional<AbilityElement> mark = FindAbilityElement(data, "o_mark");
    ASSERT_TRUE(mark);
    EXPECT_EQ(mark->Kind, AbilityElementKind::Op);
    EXPECT_EQ(mark->List, "enter");
    const VocabularyCatalog names;
    const auto label = [&](std::string_view key) {
        return AbilityElementLabel(data, *FindAbilityElement(data, key), names.Declared());
    };
    EXPECT_EQ(label("o_mark"), "Apply \xE2\x80\xA6 to \xE2\x80\xA6") << "nothing is given yet";
    EXPECT_EQ(label("o_capture"), "Charge = phase.progress");
    EXPECT_EQ(label("t_early"), "on release \xE2\x86\x92 Recover");
}

TEST(AbilityElements, AProblemsPathNamesTheInnermostElement)
{
    const JsonValue data = Charge();
    EXPECT_EQ(AbilityElementAt(data, "$.data.phases[0].then[0].when.phase_ticks")->Key, "w_min");
    EXPECT_EQ(AbilityElementAt(data, "$.data.phases[1].enter[0].verb")->Key, "o_mark");
    EXPECT_EQ(AbilityElementAt(data, "$.data.phases[1]")->Key, "p_fire");
    EXPECT_FALSE(AbilityElementAt(data, "$.data.input_default.action").has_value());
}

TEST(AbilityDocumentEdits, APhaseIsAddedAfterTheOneAskedAndMovedByKey)
{
    JsonValue data = Charge();
    const std::string added = AddAbilityPhase(data, "Aim", "p_charge");
    EXPECT_EQ(PhaseKeys(data), (std::vector<std::string>{ "p_charge", added, "p_fire", "p_recover" }));
    ASSERT_TRUE(MoveAbilityPhase(data, "p_recover", 0));
    EXPECT_EQ(PhaseKeys(data), (std::vector<std::string>{ "p_recover", "p_charge", added, "p_fire" }));
    EXPECT_EQ(FindAbilityElement(data, "w_min")->Phase, "p_charge") << "found by key wherever it now is";
}

TEST(AbilityDocumentEdits, DeletingAPhaseEndsTheTransitionsThatWentToIt)
{
    JsonValue data = Charge();
    EXPECT_EQ(AbilityTransitionsInto(data, "p_recover"), 2u);
    ASSERT_TRUE(RemoveAbilityPhase(data, "p_recover"));
    EXPECT_EQ(PhaseKeys(data), (std::vector<std::string>{ "p_charge", "p_fire" }));
    EXPECT_EQ(TransitionTo(data, "t_early"), "end");
    EXPECT_EQ(TransitionTo(data, "t_recover"), "end");
    EXPECT_EQ(TransitionTo(data, "t_fire"), "p_fire") << "the others are untouched";
}

TEST(AbilityDocumentEdits, AnOpMovesBetweenPhasesAndLists)
{
    JsonValue data = Charge();
    const std::string pulse = InsertAbilityOp(data, "p_charge", AbilityOpList::While, 0,
                                              JsonValue(JsonValue::Object{ { "op", JsonValue("cue") } }));
    ASSERT_FALSE(pulse.empty());
    const std::optional<AbilityElement> inserted = FindAbilityElement(data, pulse);
    ASSERT_TRUE(inserted);
    EXPECT_EQ(inserted->Path, "$.data.phases[0].while.ops[0]");
    ASSERT_TRUE(MoveAbilityOp(data, "o_mark", "p_charge", AbilityOpList::Enter, 0));
    EXPECT_EQ(FindAbilityElement(data, "o_mark")->Path, "$.data.phases[0].enter[0]");
    EXPECT_TRUE(FindMember(FindMember(data, "phases")->AsArray()[1], "enter")->AsArray().empty());
    EXPECT_FALSE(MoveAbilityOp(data, "t_done", "p_charge", AbilityOpList::Enter, 0)) << "only an op moves as one";
}

TEST(AbilityDocumentEdits, ACopyKeysEverythingInsideItAfresh)
{
    JsonValue data = Charge();
    const std::string copy = DuplicateAbilityElement(data, "t_fire");
    ASSERT_FALSE(copy.empty());
    std::set<std::string> keys;
    for (const AbilityElement& element : AbilityElementsOf(data))
        EXPECT_TRUE(keys.insert(element.Key).second) << "two elements share '" << element.Key << "'";
    const std::optional<AbilityElement> duplicate = FindAbilityElement(data, copy);
    ASSERT_TRUE(duplicate);
    EXPECT_EQ(duplicate->Index, 1u) << "just after the original";
    EXPECT_EQ(TransitionTo(data, copy), "p_fire");
}

// Places past either end clamp; a phase moved to where it is stays and the move
// is still taken; an unknown key changes nothing.
TEST(AbilityDocumentEdits, PlacesClampAndAnUnknownKeyChangesNothing)
{
    JsonValue data = Charge();
    ASSERT_TRUE(MoveAbilityPhase(data, "p_charge", 99));
    EXPECT_EQ(PhaseKeys(data), (std::vector<std::string>{ "p_fire", "p_recover", "p_charge" })) << "past the end is last";
    ASSERT_TRUE(MoveAbilityPhase(data, "p_recover", 1));
    EXPECT_EQ(PhaseKeys(data), (std::vector<std::string>{ "p_fire", "p_recover", "p_charge" })) << "where it is";
    EXPECT_FALSE(MoveAbilityPhase(data, "p_missing", 0));

    const std::string last = AddAbilityPhase(data, "Tail", "p_missing");
    EXPECT_EQ(PhaseKeys(data).back(), last) << "after a phase that is not there is last";

    const std::string op = InsertAbilityOp(data, "p_fire", AbilityOpList::Enter, 99,
                                           JsonValue(JsonValue::Object{ { "op", JsonValue("cue") } }));
    EXPECT_EQ(FindAbilityElement(data, op)->Path, "$.data.phases[0].enter[1]") << "past the end is last";
    ASSERT_TRUE(MoveAbilityOp(data, op, "p_fire", AbilityOpList::Enter, 0));
    EXPECT_EQ(FindAbilityElement(data, op)->Path, "$.data.phases[0].enter[0]") << "within its own list";
    ASSERT_TRUE(MoveAbilityOp(data, "o_mark", "p_recover", AbilityOpList::Exit, 99));
    EXPECT_EQ(FindAbilityElement(data, "o_mark")->Path, "$.data.phases[1].exit[0]");

    ASSERT_TRUE(RemoveAbilityElement(data, "t_early"));
    EXPECT_FALSE(FindAbilityElement(data, "t_early").has_value());
    EXPECT_EQ(FindAbilityElement(data, "t_fire")->Index, 0u) << "its neighbour keeps its place";
    EXPECT_FALSE(RemoveAbilityElement(data, "t_early"));
}

TEST(AbilityDocumentEdits, AGuardIsSetAndTakenAway)
{
    JsonValue data = Charge();
    const std::string guard =
        SetAbilityGuard(data, "o_mark", JsonValue(JsonValue::Object{ { "hit", JsonValue("l_charge") } }));
    ASSERT_FALSE(guard.empty());
    EXPECT_EQ(FindAbilityElement(data, guard)->Path, "$.data.phases[1].enter[0].when");
    (void)SetAbilityGuard(data, "o_mark", JsonValue());
    EXPECT_FALSE(FindAbilityElement(data, guard).has_value());
    EXPECT_TRUE(SetAbilityGuard(data, "p_fire", JsonValue(JsonValue::Object{})).empty()) << "a phase takes no guard";
}

TEST(AbilityRecipes, EveryRecipeIsAnAbilityTheEngineResolves)
{
    const VocabularyCatalog names;
    for (const AbilityRecipe& recipe : AbilityRecipes())
    {
        const JsonValue data = recipe.Make();
        for (const AbilityDiagnostic& diagnostic : CheckAbilityData(data, "asset://abilities/new.sdata", names.Names()))
            EXPECT_NE(diagnostic.Severity, AbilityDiagnosticSeverity::Error)
                << recipe.Name << ": " << diagnostic.Code << " " << diagnostic.Path << " " << diagnostic.Message;
        EXPECT_NE(recipe.Make().Find("phases")->AsArray().front().Find("key")->AsString(),
                  data.Find("phases")->AsArray().front().Find("key")->AsString())
            << recipe.Name << " mints its keys each time it is made";
    }
}

TEST(AbilityChecks, AProblemNamesItsElementAndKeepsItsPath)
{
    JsonValue data = Charge();
    (void)SetAbilityElementMember(data, "o_mark", "verb", JsonValue("effect.aply"));
    const VocabularyCatalog names;
    const std::vector<AbilityDiagnostic> diagnostics = CheckAbilityData(data, "asset://abilities/charge.sdata",
                                                                        names.Names());
    const auto unknown = std::ranges::find(diagnostics, std::string("verb_unknown"), &AbilityDiagnostic::Code);
    ASSERT_NE(unknown, diagnostics.end());
    const std::vector<Problem> problems = AbilityProblems({ *unknown }, data, names.Declared(), DocumentRef{});
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_TRUE(problems.front().Message.starts_with("Fire \xE2\x80\xBA effect.aply: ")) << problems.front().Message;
    EXPECT_EQ(AbilityElementAt(data, problems.front().Location)->Key, "o_mark");
}

TEST(AbilityChecks, APulseWithMoreCuesThanARecordHasPlacesForIsAProblemAtItsPhase)
{
    const auto problemsOf = [](std::size_t cues) {
        std::string ops;
        for (std::size_t cue = 0; cue < cues; ++cue)
            ops += std::string(cue == 0 ? "" : ", ") + R"({ "key": "o_)" + std::to_string(cue)
                 + R"(", "op": "cue", "cue": "cue.flash" })";
        const JsonValue data = *JsonParse(R"({ "phases": [ { "key": "p_fire", "name": "Fire",
            "while": { "every": 1, "ops": [ )" + ops + R"( ] },
            "then": [ { "key": "t_end", "on": "timeout", "ticks": 5, "to": "end" } ] } ] })");
        const VocabularyCatalog names;
        std::vector<AbilityDiagnostic> diagnostics =
            CheckAbilityData(data, "asset://abilities/automatic.sdata", names.Names());
        std::erase_if(diagnostics, [](const AbilityDiagnostic& diagnostic) { return diagnostic.Code != "capacity"; });
        return AbilityProblems(diagnostics, data, names.Declared(), DocumentRef{});
    };
    EXPECT_TRUE(problemsOf(kAbilityPulseCueCapacity).empty());
    const std::vector<Problem> problems = problemsOf(kAbilityPulseCueCapacity + 1);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems[0].Severity, ProblemSeverity::Error);
    EXPECT_EQ(problems[0].Message,
              "Fire: 'Fire' gives 5 cues in a pulse; limit 4. One cue can show any number of things at its place");
}

// Given the mounted assets, the Workbench checks an asset an operation names the
// way the runtime does when it declares the content: there, and of the verb's kind.
TEST(AbilityChecks, AnAssetAnOperationNamesIsCheckedAgainstTheMountedAssets)
{
    const JsonValue data = *JsonParse(R"({
        "phases": [ { "key": "p_a",
            "enter": [ { "key": "o_sound", "op": "invoke", "verb": "audio.play",
                         "arguments": { "sound": { "data": "asset://sounds/missing.sdata" } } } ],
            "then": [ { "key": "t_end", "to": "end" } ] } ] })");
    const VocabularyCatalog names;
    LoggingProvider logging;
    AssetRegistry assets(logging);
    ASSERT_TRUE(assets.Register(AssetRecord{ .Type = AssetType::Material,
                                             .SourceKind = AssetSourceKind::File,
                                             .Path = "asset://sounds/wrong.smat",
                                             .Content = LooseFile("wrong.smat") }));
    const auto messages = [&](const JsonValue& ability, const AssetRegistry* mounted) {
        AbilityDeclaration compiled;
        std::string all;
        for (const AbilityDiagnostic& diagnostic :
             CheckAbilityData(ability, "asset://abilities/sound.sdata", names.Names(), compiled, mounted))
            all += diagnostic.Message + "\n";
        return all;
    };

    EXPECT_TRUE((messages(data, &assets).find("no asset at 'asset://sounds/missing.sdata'") != std::string::npos));
    EXPECT_FALSE((messages(data, nullptr).find("no asset at") != std::string::npos)) << "nothing mounted, nothing to check against";

    JsonValue wrong = data;
    (void)SetAbilityElementMember(wrong, "o_sound", "arguments",
                                  *JsonParse(R"({ "sound": { "data": "asset://sounds/wrong.smat" } })"));
    EXPECT_TRUE((messages(wrong, &assets).find("is a Material asset; the verb wants Data") != std::string::npos))
        << messages(wrong, &assets);
}
