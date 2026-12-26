// An author sets a situation by hand and sees what an agent of the profile being edited would do in it, and why.

#include "DataSheetFixture.h"
#include "data/DataSubtypeAuthoring.h"
#include "decision/DecisionProfileAuthoring.h"
#include "vocabulary/ProjectVocabulary.h"

#include <authored/AuthoredDataRead.h>
#include <logic/decision/DecisionProfile.h>

#include <algorithm>
#include <format>
#include <optional>

namespace
{
constexpr std::string_view kFar = "how far the agent's target is (m)";
constexpr std::string_view kSees = "the agent sees its target";

struct SituationLabTest : DataSheetFixture
{
    ProjectVocabulary Vocabulary{ Assets, {} };
    DataSubtypeAuthoringRegistry Authoring;
    IDataSubtypeAuthoring* Lab = nullptr;

    void SetUp() override
    {
        DataSchema agents;
        agents.TypeName = "test.agent";
        AuthoredValueTraits<DecisionProfile>::Describe(agents.Root);
        ASSERT_TRUE(Assets.DataSchemas.Register(std::move(agents)));
        ASSERT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.agent", .Compile = [](const JsonValue&) { return DataAssetCompileResult{}; } }));
        Write("wait.sdata", Tactic("wait"));
        Write("throw.sdata", Tactic("throw", R"(, "tags": [ "movement.grounded" ],
            "needs": [ { "query": "decision.sees_target", "require": { "expect": true } },
                       { "query": "decision.seconds_since_tactic", "arguments": { "tag": { "tag": "movement.grounded" } },
                         "require": { "min": 4 } } ])"));
        Write("leap.sdata", Tactic("leap", R"(, "commits": true)"));
        Write("flank.sdata", Tactic("flank", R"(, "position": "asset://data/beside.sdata",
            "claim": { "tag": "movement.grounded" })"));
        Write("beside.sdata", R"({ "type": "candidates.evaluation", "version": 1, "data": { "generators": [
            { "generator": "candidates.generator.points", "arguments": { "slot": "querier" } } ] } })");
        // "calm" waits; near its target, "angry" throws, leaps or flanks.
        Write("brute.sdata", R"({ "type": "test.agent", "version": 1, "data": { "name": "brute", "hostile": "movement.grounded",
            "states": [
                { "name": "calm", "tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ],
                  "exits": [ { "to": "angry", "when": [ { "query": "decision.target_distance", "require": { "max": 10 } } ] } ] },
                { "name": "angry", "stay_at_least": 3, "tactics": [
                    { "name": "throw", "tactic": "asset://data/throw.sdata" },
                    { "name": "flank", "tactic": "asset://data/flank.sdata", "prefers": [ { "query": "decision.target_distance",
                      "score": { "weight": 1, "curve": { "shape": "linear", "low": 0, "high": 20 } } } ] },
                    { "name": "leap", "tactic": "asset://data/leap.sdata", "prefers": [ { "query": "decision.option_seconds",
                      "score": { "weight": 1, "curve": { "shape": "linear", "low": 0, "high": 100 } } } ] } ],
                  "exits": [ { "to": "calm", "when": [ { "query": "decision.target_distance", "require": { "min": 30 } } ] } ] } ] } })");
        OpenContent({ "test.agent", "decision.tactic", "candidates.evaluation" });
        RegisterDecisionProfileAuthoring(Authoring, Assets, Vocabulary);
        Show("brute");
        Lab = Authoring.Find("test.agent");
        ASSERT_NE(Lab, nullptr);
        Lab->Update(*Document, *Set);
    }

    void TearDown() override
    {
        Authoring = {};
        DataSheetFixture::TearDown();
    }

    static std::string Tactic(std::string_view ability, std::string_view more = "")
    {
        return std::format(R"({{ "type": "decision.tactic", "version": 1, "data": {{ "ability": "asset://abilities/{}.sdata"{} }} }})",
                           ability, more);
    }

    [[nodiscard]] IPropertySource& Controls() const { return *Lab->Sections(*Document).at(0).Source; }

    // The row called `label`, in the situation or in what comes of it.
    [[nodiscard]] std::optional<PropertyNode> Labelled(std::string_view label) const
    {
        for (const PropertySection& section : Lab->Sections(*Document))
            if (std::optional<PropertyNode> found = LabelledIn(section.Source->Nodes(), label))
                return found;
        return std::nullopt;
    }

    static std::optional<PropertyNode> LabelledIn(const std::vector<PropertyNode>& nodes, std::string_view label)
    {
        for (const PropertyNode& node : nodes)
        {
            if (node.Descriptor.Label == label)
                return node;
            if (std::optional<PropertyNode> child = LabelledIn(node.Children, label))
                return child;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::string Reads(std::string_view label) const
    {
        const std::optional<PropertyNode> row = Labelled(label);
        return row ? row->Value : "<no such row>";
    }

    void Give(std::string_view label, std::string_view value)
    {
        const std::optional<PropertyNode> row = Labelled(label);
        ASSERT_TRUE(row.has_value()) << label;
        ASSERT_TRUE(Controls().BeginEdit(row->Key)) << label;
        ASSERT_EQ(Controls().CommitEdit(row->Key, value), PropertyEditResult::Applied) << label;
        Lab->Update(*Document, *Set);
    }
};
} // namespace

TEST_F(SituationLabTest, WhatItDoesFollowsWhatItFinds)
{
    Give(kFar, "50");
    EXPECT_EQ(Reads("It does"), "wait");
    EXPECT_EQ(Reads("In state"), "calm");
    EXPECT_TRUE(Labelled("To angry: not now").has_value());

    Give(kFar, "5");
    EXPECT_TRUE(Labelled("To angry: taken").has_value());
    EXPECT_EQ(Reads("It does"), "flank") << "it does not see its target, so it cannot throw";
    EXPECT_TRUE(Labelled("throw: cannot run").has_value());
    EXPECT_TRUE(Labelled("flank: scores 0.25").has_value());

    Give(kSees, "Yes");
    EXPECT_EQ(Reads("It does"), "throw");
    EXPECT_EQ(Reads("Because"), "It scores best");
}

TEST_F(SituationLabTest, ARuleSaysWhatItReadAndWhatThatWasWorth)
{
    Give(kFar, "5");
    const std::optional<PropertyNode> refused = Labelled("throw: cannot run");
    ASSERT_TRUE(refused.has_value());
    EXPECT_EQ(refused->Children.at(0).Value, "no, needs yes: this rules it out");
    EXPECT_EQ(refused->Children.at(1).Value, "not asked, needs at least 4");
    const std::optional<PropertyNode> weighed = Labelled("flank: scores 0.25");
    ASSERT_TRUE(weighed.has_value());
    EXPECT_EQ(weighed->Children.at(0).Value, "5, worth 0.25 of 1, weight 1");
}

TEST_F(SituationLabTest, ATacticWithNowhereToGoOrNoPlaceInItsClaimGivesWay)
{
    Give(kFar, "5");
    Give("flank finds a place to go", "false");
    EXPECT_EQ(Reads("It tries"), "flank, which finds nowhere to go");
    EXPECT_EQ(Reads("It does"), "leap");

    Give("flank finds a place to go", "true");
    Give("Others leave it a place in movement.grounded", "false");
    EXPECT_FALSE(Labelled("It tries").has_value());
    EXPECT_TRUE(Labelled("flank: no room for it").has_value());
    EXPECT_EQ(Reads("It does"), "leap");
}

TEST_F(SituationLabTest, WhatItRunsAnswersForItselfAndHoldsItWhenItCommits)
{
    Give("In state", "angry");
    Give(kFar, "5");
    Give("Running", "leap");
    Give("Since (s)", "80");
    EXPECT_FALSE(Labelled("how long the agent has held its option (s)").has_value()) << "said by 'Since'";
    EXPECT_EQ(Reads("It does"), "Goes on with leap");
    EXPECT_EQ(Reads("Because"), "It commits, so nothing else is weighed");

    Give("Its ability", "Has just ended");
    EXPECT_EQ(Reads("It does"), "flank");
}

TEST_F(SituationLabTest, AStateIsLeftOnlyOnceItHasBeenStayedInLongEnough)
{
    Give("In state", "angry");
    Give(kFar, "40");
    Give("For (s)", "1");
    EXPECT_TRUE(Labelled("To calm: it may not leave yet, and this does not interrupt").has_value()
                || Reads("To calm") == "it may not leave yet, and this does not interrupt");
    EXPECT_EQ(Reads("It does"), "flank");
    Give("For (s)", "4");
    EXPECT_EQ(Reads("It does"), "wait");
}

TEST_F(SituationLabTest, ATacticsRestRunsFromItsClock)
{
    Give(kFar, "5");
    Give(kSees, "Yes");
    Give("how long ago the agent ended a tactic tagged movement.grounded (s)", "2");
    EXPECT_EQ(Reads("It does"), "flank") << "it threw 2 s ago and must rest for 4";
}

TEST_F(SituationLabTest, AnAnswerMayBeMissing)
{
    Give(kFar, "5");
    const std::optional<PropertyNode> far = Labelled(kFar);
    ASSERT_TRUE(far.has_value());
    EXPECT_EQ(Controls().Act(far->Key, "no_answer", {}), PropertyEditResult::Applied);
    Lab->Update(*Document, *Set);
    EXPECT_EQ(Reads(kFar), "");
    EXPECT_EQ(Reads("It does"), "wait") << "a distance it does not know is not within 10 m";
}

TEST_F(SituationLabTest, TheSituationStandsWhileTheProfileAndItsTacticsAreEdited)
{
    Give(kFar, "15");
    EXPECT_EQ(Reads("It does"), "wait");
    ASSERT_EQ(Commit("$.data.states[0].exits[0].when[0].require.max", "20"), PropertyEditResult::Applied);
    Lab->Update(*Document, *Set);
    EXPECT_EQ(Reads(kFar), "15");
    EXPECT_EQ(Reads("It does"), "flank");
}

TEST_F(SituationLabTest, OnlyATypeThatHoldsAProfileGetsIt)
{
    EXPECT_EQ(Authoring.Find("decision.tactic"), nullptr);
    EXPECT_EQ(Authoring.Find("candidates.evaluation"), nullptr);
}
