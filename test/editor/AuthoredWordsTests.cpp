#include "logic/LogicStepWords.h"
#include "vocabulary/AuthoredWords.h"
#include "vocabulary/VocabularyCatalog.h"

#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

// Conditions, steps and exits as a person reads them, wherever they are written.

namespace
{
class AuthoredWords : public ::testing::Test
{
protected:
    [[nodiscard]] AuthoredWording Wording() const { return { .Names = Declared, .Definition = &Graph }; }
    [[nodiscard]] std::string Condition(std::string_view json) const
    {
        return WordsForCondition(Wording(), *JsonParse(json));
    }
    [[nodiscard]] std::string Step(std::string_view json) const { return LogicStepSentence(*JsonParse(json), Wording()); }
    [[nodiscard]] std::string Exit(std::string_view json) const
    {
        return LogicStateExitSentence(*JsonParse(json), Wording());
    }

    VocabularyCatalog Catalog;
    AuthoringNames Declared = Catalog.Declared();
    JsonValue Graph = *JsonParse(R"({
        "slots": [{ "key": "gate", "label": "North gate" }, { "key": "lamps", "most": 4 }],
        "variables": [{ "key": "waves", "type": "integer" }],
        "states": [{ "key": "shut", "label": "Shut in" }] })");
};
} // namespace

TEST_F(AuthoredWords, AConditionReadsAsWhatItAsks)
{
    EXPECT_EQ(Condition(R"({ "entity": "instigator", "has": ["sencha.rigid_body"], "tags": { "any": ["A", "B"] } })"),
              "instigator has sencha.rigid_body and has any of A, B");
    EXPECT_EQ(Condition(R"({ "tag": { "variable": "struck" }, "tags": { "all": ["Weapon"], "none": ["Weapon.Melee"] } })"),
              "struck is Weapon and is not Weapon.Melee");
    EXPECT_EQ(Condition(R"({ "gone": { "slot": "gate" } })"), "North gate is gone") << "called what the graph calls it";
    EXPECT_EQ(Condition(R"({ "value": { "variable": "waves" }, "at_least": 2, "below": 5 })"),
              "waves \xE2\x89\xA5 2, < 5");
    EXPECT_EQ(Condition(R"({ "query": "seat.seated", "arguments": { "occupant": "instigator" }, "expect": false })"),
              "not (instigator is seated)");
    EXPECT_EQ(Condition(R"({ "query": "vehicle.speed", "arguments": { "vehicle": { "slot": "gate" } }, "require": { "min": 3 } })"),
              "North gate's speed \xE2\x89\xA5 3");
    EXPECT_EQ(Condition(R"({ "any": [{ "gone": "source" }, { "not": { "gone": "instigator" } }] })"),
              "(source is gone or not (instigator is gone))");
    EXPECT_EQ(Condition("{}"), "\xE2\x80\xA6") << "nothing chosen yet";
    EXPECT_EQ(Condition(R"({ "gone": "" })"), "\xE2\x80\xA6 is gone");
}

TEST_F(AuthoredWords, AStepReadsAsASentence)
{
    EXPECT_EQ(Step(R"({ "hold": "joint.motor_hold",
                        "arguments": { "joint": { "slot": "gate" }, "mode": { "const": "position" }, "target": 0 }, "until": "opened" })"),
              "Hold North gate's motor: Position 0 until opened ends");
    EXPECT_EQ(Step(R"({ "wait_for": "sensor.enter", "at": { "slot": "gate" } })"), "Wait until North gate is entered");
    EXPECT_EQ(Step(R"({ "on_event": "sensor.enter" })"), "When this is entered") << "at the graph's own entity";
    EXPECT_EQ(Step(R"({ "on_event": "sensor.enter", "anywhere": true, "when": [{ "gone": "source" }] })"),
              "When anything is entered, if source is gone");
    EXPECT_EQ(Step(R"({ "wait_for": "sensor.enter", "at": { "slot": "gate" }, "anywhere": false })"),
              "Wait until North gate is entered");
    EXPECT_EQ(Step(R"({ "on_event": "sensor.enter", "when": [] })"), "When this is entered") << "it asks for nothing";
    EXPECT_EQ(Step(R"({ "if": [] })"), "If \xE2\x80\xA6");
    EXPECT_EQ(Step(R"({ "wait": { "const": 2.5 } })"), "Wait 2.5 s");
    EXPECT_EQ(Step(R"({ "wait": { "between": [1, 3] } })"), "Wait between 1 s and 3 s");
    EXPECT_EQ(Step(R"({ "for_each": "lamps", "as": "lamp", "in_turn": true })"), "For each lamp of lamps, one at a time");
    EXPECT_EQ(Step(R"({ "for_each": "lamps", "in_turn": false })"), "For each of lamps");
    EXPECT_EQ(Step(R"({ "choose": "random" })"), "Choose one at random");
    EXPECT_EQ(Step(R"({ "set": "waves", "to": 3 })"), "Set waves to 3");
    EXPECT_EQ(Step(R"({ "go_to": "shut" })"), "Go to Shut in");
    EXPECT_EQ(Step(R"({ "graph": { "data": "asset://graphs/gate_cycle.sdata" } })"), "Run gate_cycle");
    EXPECT_EQ(Step(R"({ "verb": "game.unknown" })"), "game.unknown") << "by its name, when nobody declares it";
    EXPECT_EQ(Step("{}"), "Not a step");
}

TEST_F(AuthoredWords, AnExitReadsAsWhenItIsTaken)
{
    EXPECT_EQ(Exit(R"({ "to": "shut", "on_event": "sensor.exit", "at": { "slot": "gate" } })"),
              "When North gate is left");
    EXPECT_EQ(Exit(R"({ "to": "shut", "on_event": "sensor.exit", "when": [] })"), "When this is left");
    EXPECT_EQ(Exit(R"({ "to": "shut", "when": [] })"), "Once \xE2\x80\xA6");
    EXPECT_EQ(Exit(R"({ "to": "shut", "when": [{ "gone": { "slot": "gate" } }, { "value": { "variable": "waves" }, "above": 3 }] })"),
              "Once North gate is gone and waves > 3");
}

TEST_F(AuthoredWords, SomethingDeclaredWithNoPhraseReadsAsItsNameAndWhatItIsGiven)
{
    VerbDefinition verb;
    verb.Name = "test.ring";
    verb.DisplayName = "Ring";
    verb.Arguments.Children.push_back(MakeDataField(DataFieldKind::Float, "times", {}));
    VerbRegistry verbs;
    VerbRegistrationScope scope(verbs, "test");
    (void)scope.Declare(std::move(verb));
    ASSERT_TRUE(scope.Commit());
    const AuthoringNames names{ .Verbs = &verbs, .Sources = {}, .StartsAt = {} };
    const JsonValue twice = *JsonParse(R"({ "times": 2 })");
    EXPECT_EQ(WordsForVerb({ .Names = names }, "test.ring", &twice), "Ring: 2");
    EXPECT_EQ(WordsForVerb({ .Names = names }, "test.ring", nullptr), "Ring");
}
