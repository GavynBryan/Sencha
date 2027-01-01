#include "DataSheetFixture.h"
#include "vocabulary/VocabularyCatalog.h"

#include <authored/AuthoredValueTraits.h>
#include <logic/decision/DecisionProfile.h>

#include <algorithm>

// A rule in the sheet: its question is picked from the ones there are, and only what can judge
// the answer is offered.
namespace
{
constexpr std::string_view kNear = "$.data.criteria[0]";
constexpr std::string_view kBackstop = "$.data.criteria[1]";
constexpr std::string_view kSeen = "$.data.criteria[2]";
constexpr std::string_view kAsked = "$.data.criteria[3]";
constexpr std::string_view kAskedWithMore = "$.data.criteria[4]";
constexpr std::string_view kCount = "$.data.tactics[0].prefers[0]";
constexpr std::string_view kSees = "$.data.tactics[0].prefers[1]";

struct RuleRowsTest : DataSheetFixture
{
    VocabularyCatalog Vocabulary;

    void SetUp() override
    {
        Write("place.sdata", R"({ "type": "candidates.evaluation", "version": 1, "data": {
            "generators": [ { "generator": "candidates.generator.ring", "arguments": { "outer_radius": 5 } } ],
            "criteria": [
                { "measure": "candidates.measure.distance", "score": {} },
                { "measure": "candidates.measure.backstop", "score": {} },
                { "measure": "candidates.measure.visibility", "score": {}, "require": {} },
                { "measure": "candidates.measure.authored_query", "score": {},
                  "arguments": { "query": "decision.sees_target", "entity_argument": "Target" } },
                { "measure": "candidates.measure.authored_query", "score": {},
                  "arguments": { "query": "decision.sees_target", "entity_argument": "Target", "arguments": {},
                                 "shape": "round" } } ] } })");
        // Every game has a type of its own for what its agents decide with.
        DataSchema agents;
        agents.TypeName = "test.agent";
        AuthoredValueTraits<DecisionProfile>::Describe(agents.Root);
        ASSERT_TRUE(Assets.DataSchemas.Register(std::move(agents)));
        ASSERT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.agent", .Compile = [](const JsonValue&) { return DataAssetCompileResult{}; } }));
        Write("fighter.sdata", R"({ "type": "test.agent", "version": 1, "data": { "tactics": [
            { "name": "rush", "prefers": [ { "query": "decision.allies.count", "score": {} },
                                           { "query": "decision.sees_target", "score": {} } ] } ] } })");
        OpenContent({ "test.agent", "candidates.evaluation" });
        Store.SetQueries([this] { return &Vocabulary.Queries(); });
    }

    void TearDown() override
    {
        Store.SetQueries({});
        DataSheetFixture::TearDown();
    }

    // What `member` of the rule at `rule` may still be given.
    [[nodiscard]] std::vector<std::string> Offered(std::string_view rule, std::string_view member) const
    {
        const PropertyNode row = Row(std::string(rule) + std::string(member));
        const auto add = std::ranges::find(row.Descriptor.Verbs, "add", &PropertyVerb::Id);
        return add != row.Descriptor.Verbs.end() ? add->Choices : std::vector<std::string>{};
    }

    [[nodiscard]] std::string ProblemOf(std::string_view rule) const
    {
        const PropertyNode* note = Find(std::string(rule) + ".answer!");
        return note != nullptr ? note->Value : std::string{};
    }

    static bool Has(const std::vector<std::string>& names, std::string_view name)
    {
        return std::ranges::find(names, name) != names.end();
    }
};
} // namespace

TEST_F(RuleRowsTest, AQuestionIsPickedFromTheOnesARuleCanAsk)
{
    Show("fighter");
    const PropertyNode query = Row(std::string(kSees) + ".query");
    EXPECT_EQ(query.Descriptor.Kind, PropertyKind::Choice);
    EXPECT_EQ(query.Value, "decision.sees_target");
    EXPECT_TRUE(Has(query.Descriptor.Choices, "decision.allies.count"));
    EXPECT_FALSE(Has(query.Descriptor.Choices, "decision.target_point")) << "a position cannot be judged";
    EXPECT_TRUE(std::ranges::is_sorted(query.Descriptor.Choices));

    Show("place");
    const PropertyNode measure = Row(std::string(kNear) + ".measure");
    EXPECT_EQ(measure.Descriptor.Kind, PropertyKind::Choice);
    EXPECT_TRUE(Has(measure.Descriptor.Choices, "candidates.measure.backstop"));
}

TEST_F(RuleRowsTest, AQuestionNobodyDeclaresIsKeptAndEveryWayToJudgeItIsOffered)
{
    Show("fighter");
    const std::string query = std::string(kSees) + ".query";
    ASSERT_EQ(Commit(query, "game.not_yet"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(query).Value, "game.not_yet");
    EXPECT_TRUE(Has(Row(query).Descriptor.Choices, "game.not_yet"));
    EXPECT_EQ(Offered(kSees, ".score"), (std::vector<std::string>{ "Curve", "Expect", "Weight" }));
    EXPECT_EQ(ProblemOf(kSees), "");

    Store.SetQueries({});
    EXPECT_EQ(Row(query).Descriptor.Kind, PropertyKind::Text) << "with no names to pick from it is typed";
}

TEST_F(RuleRowsTest, WhatAMeasureThatAsksAQueryDoesNotTakeIsShownToBeTakenAway)
{
    Show("place");
    const std::string shape = std::string(kAskedWithMore) + ".arguments.shape";
    ASSERT_NE(Find(shape), nullptr);
    EXPECT_EQ(Properties->Act(shape, "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Find(shape), nullptr);
}

TEST_F(RuleRowsTest, OnlyWhatFitsTheAnswerIsOffered)
{
    Show("fighter");
    EXPECT_EQ(Offered(kCount, ".score"), (std::vector<std::string>{ "Curve", "Weight" }));
    EXPECT_EQ(Offered(kSees, ".score"), (std::vector<std::string>{ "Expect", "Weight" }));

    Show("place");
    EXPECT_EQ(Offered(kNear, ".score"), (std::vector<std::string>{ "Curve", "Weight" }));
    EXPECT_EQ(Offered(kBackstop, ".score"), (std::vector<std::string>{ "Expect", "Weight" }));
    EXPECT_EQ(Offered(kSeen, ".score"), (std::vector<std::string>{ "Curve", "Weight" }));
    EXPECT_EQ(Offered(kAsked, ".score"), (std::vector<std::string>{ "Expect", "Weight" }))
        << "a measure that asks a query judges what the query answers";
    EXPECT_TRUE(Has(Offered(kSeen, ".require"), "Expect")) << "a share may be asked to be whole or none";
}

TEST_F(RuleRowsTest, AMemberThatNoLongerFitsIsShownWithTheReasonUntilItIsTakenOut)
{
    Show("fighter");
    ASSERT_EQ(Properties->Act(std::string(kCount) + ".score", "add", "Curve"), PropertyEditResult::Applied);
    EXPECT_EQ(ProblemOf(kCount), "");
    ASSERT_EQ(Commit(std::string(kCount) + ".query", "decision.sees_target"), PropertyEditResult::Applied);
    EXPECT_NE(Find(std::string(kCount) + ".score.curve"), nullptr);
    EXPECT_NE(ProblemOf(kCount).find("has no curve"), std::string::npos) << ProblemOf(kCount);

    ASSERT_EQ(Properties->Act(std::string(kCount) + ".score.curve", "remove", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Properties->Act(std::string(kCount) + ".score", "add", "Expect"), PropertyEditResult::Applied);
    EXPECT_EQ(ProblemOf(kCount), "");
}
