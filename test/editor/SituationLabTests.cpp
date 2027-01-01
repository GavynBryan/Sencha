// An author sets a situation by hand and sees what an agent of the profile being edited would do in it, and why.

#include "../support/CapturedLog.h"
#include "DecisionProfileFixture.h"
#include "decision/DecisionLab.h"
#include "decision/DecisionProfileData.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>

namespace
{
constexpr std::string_view kFar = "how far its target is (m)";
constexpr std::string_view kSees = "it sees its target";

struct SituationLabTest : DecisionProfileFixture
{
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
    std::unique_ptr<DecisionLab> Lab;

    void SetUp() override
    {
        DecisionProfileFixture::SetUp();
        Lab = std::make_unique<DecisionLab>(Assets, Vocabulary);
        Look("brute");
    }

    void Look(std::string_view agent)
    {
        Show(agent);
        for (const auto& error : Document->ValidationErrors())
            ADD_FAILURE() << error.Path << ": " << error.Message;
        Lab->Update(Document, Store);
        ASSERT_EQ(Lab->Sections().size(), 3u);
        ASSERT_TRUE(Labelled("It does").has_value()) << Reads("Situation") << testing::PrintToString(Log.Errors());
    }

    void LookAtOneWith(std::string_view members) { Look(WriteAgent(members)); }

    void TearDown() override
    {
        Lab.reset();
        DecisionProfileFixture::TearDown();
    }

    [[nodiscard]] IPropertySource& Controls() const { return *Lab->Sections().at(1).Source; }

    // The row called `label`, in the situation or in what comes of it.
    [[nodiscard]] std::optional<PropertyNode> Labelled(std::string_view label) const
    {
        for (const PropertySection& section : Lab->Sections())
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
        const std::optional<PropertyNode> row = LabelledIn(Controls().Nodes(), label);
        ASSERT_TRUE(row.has_value()) << label;
        ASSERT_TRUE(Controls().BeginEdit(row->Key)) << label;
        ASSERT_EQ(Controls().CommitEdit(row->Key, value), PropertyEditResult::Applied) << label;
        Lab->Update(Document, Store);
    }
};
} // namespace

TEST_F(SituationLabTest, WhatItDoesFollowsWhatItFinds)
{
    Give(kFar, "50");
    EXPECT_EQ(Reads("It does"), "wait");
    EXPECT_EQ(Reads("It is then in"), "calm");
    EXPECT_TRUE(Labelled("To angry: not now").has_value());

    Give(kFar, "5");
    EXPECT_TRUE(Labelled("To angry: taken").has_value());
    EXPECT_EQ(Reads("It is then in"), "angry, from calm");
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
    EXPECT_EQ(refused->Descriptor.Tooltip, "it sees its target: no, needs yes");
    EXPECT_EQ(refused->Children.at(0).Value, "no, needs yes");
    EXPECT_EQ(refused->Children.at(1).Value, "not asked, needs at least 4");
    const std::optional<PropertyNode> weighed = Labelled("flank: scores 0.25");
    ASSERT_TRUE(weighed.has_value());
    EXPECT_EQ(weighed->Children.at(0).Value, "5 m, worth 0.25 of 1, weight 1");
}

TEST_F(SituationLabTest, ATacticWithNowhereToGoOrNoPlaceInItsClaimGivesWay)
{
    Give(kFar, "5");
    Give("flank finds a place to go", "false");
    EXPECT_EQ(Reads("Because"), "It scores best, after flank found nowhere to go");
    EXPECT_EQ(Reads("flank"), "<no such row>");
    EXPECT_TRUE(Labelled("flank: finds nowhere to go").has_value()) << "which is not that its claim is full";
    EXPECT_EQ(Reads("It does"), "leap");

    Give("flank finds a place to go", "true");
    Give("Others leave it a place in movement.grounded", "false");
    EXPECT_EQ(Reads("Because"), "It scores best");
    EXPECT_TRUE(Labelled("flank: no room for it").has_value());
    EXPECT_EQ(Reads("It does"), "leap");
}

TEST_F(SituationLabTest, WhatItRunsAnswersForItselfAndHoldsItWhenItCommits)
{
    Give("In state", "angry");
    Give(kFar, "5");
    Give("Running", "leap");
    Give("Since (s)", "80");
    EXPECT_FALSE(Labelled("how long it has held its option (s)").has_value()) << "said by 'Since'";
    EXPECT_EQ(Reads("It does"), "Goes on with leap");
    EXPECT_EQ(Reads("Because"), "It commits, so nothing else is weighed");

    Give("Its ability", "Has just ended");
    EXPECT_EQ(Reads("It does"), "leap") << "again, for it scores best";
    Give("Since (s)", "10");
    EXPECT_EQ(Reads("It does"), "flank");
}

TEST_F(SituationLabTest, AStateIsLeftOnlyOnceItHasBeenStayedInLongEnough)
{
    Give("In state", "angry");
    Give(kFar, "40");
    Give("In its state for (s)", "1");
    EXPECT_EQ(Reads("To calm"), "it may not leave yet, and this does not interrupt");
    EXPECT_EQ(Reads("It does"), "flank");
    Give("In its state for (s)", "4");
    EXPECT_EQ(Reads("It does"), "wait");
}

TEST_F(SituationLabTest, ATacticsRestRunsFromItsClock)
{
    Give(kFar, "5");
    Give(kSees, "Yes");
    Give("how long ago it ended a tactic tagged movement.grounded (s)", "2");
    EXPECT_EQ(Reads("It does"), "flank") << "it threw 2 s ago and must rest for 4";
}

TEST_F(SituationLabTest, AnAnswerMayBeMissing)
{
    Give(kFar, "5");
    const std::optional<PropertyNode> far = Labelled(kFar);
    ASSERT_TRUE(far.has_value());
    EXPECT_EQ(Controls().Act(far->Key, "no_answer", {}), PropertyEditResult::Applied);
    Lab->Update(Document, Store);
    EXPECT_EQ(Reads(kFar), "");
    EXPECT_EQ(Reads("It does"), "wait") << "a distance it does not know is not within 10 m";
}

TEST_F(SituationLabTest, TheSituationStandsWhileTheProfileIsEdited)
{
    Give(kFar, "15");
    EXPECT_EQ(Reads("It does"), "wait");
    ASSERT_EQ(Commit("$.data.states[0].exits[0].when[0].require.max", "20"), PropertyEditResult::Applied);
    Lab->Update(Document, Store);
    EXPECT_EQ(Reads(kFar), "15");
    EXPECT_EQ(Reads("It does"), "flank");
}

TEST_F(SituationLabTest, AnEditOfATacticShowsInWhatUsesIt)
{
    Give(kFar, "5");
    EXPECT_EQ(Reads("It does"), "flank");
    Show("throw");
    ASSERT_EQ(Commit("$.data.needs[0].require.expect", "false"), PropertyEditResult::Applied);
    Look("brute");
    EXPECT_EQ(Reads(kFar), "5");
    EXPECT_EQ(Reads("It does"), "throw") << "it now throws at what it does not see";
}

TEST_F(SituationLabTest, AClaimOnATagNobodyDeclaresIsSaidToNeverRun)
{
    LookAtOneWith(R"("tactics": [ { "name": "haunt", "tactic": "asset://data/ghost.sdata" }, { "name": "wait", "tactic": "asset://data/wait.sdata" } ])");
    EXPECT_EQ(Reads("It does"), "wait");
    EXPECT_EQ(Reads("haunt"), "never runs, its claim is not a tag of the project's");
}

TEST_F(SituationLabTest, TimeInTheOnlyStateIsAskedForWhenSomethingReadsIt)
{
    LookAtOneWith(R"("tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ])");
    EXPECT_FALSE(Labelled("In its state for (s)").has_value());

    LookAtOneWith(R"("tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata", "prefers": [ { "query": "decision.state_seconds",
        "score": { "weight": 1, "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] } ])");
    Give("In its state for (s)", "4");
    EXPECT_TRUE(Labelled("wait: scores 0.40").has_value());
}

TEST_F(SituationLabTest, ATacticIsHeldForAsLongAsTheProfileSays)
{
    LookAtOneWith(R"("tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata", "hold_for": 6, "prefers": [ { "query": "decision.option_seconds",
        "score": { "weight": 0.5, "curve": { "shape": "linear", "low": 100, "high": 200 } } } ] },
        { "name": "leap", "tactic": "asset://data/leap.sdata" } ])");
    Give("Running", "wait");
    Give("Since (s)", "2");
    EXPECT_EQ(Reads("It does"), "Goes on with wait");
    EXPECT_EQ(Reads("Because"), "It is held for 6 s once chosen");
    Give("Since (s)", "7");
    EXPECT_EQ(Reads("It does"), "leap");
}

TEST_F(SituationLabTest, AStateThatPicksNearTheBestDrawsAgainWhenAsked)
{
    LookAtOneWith(R"("states": [ { "name": "idle", "choose": "near_best", "band_width": 0.1, "tactics": [
        { "name": "wait", "tactic": "asset://data/wait.sdata" }, { "name": "leap", "tactic": "asset://data/leap.sdata" } ] } ])");
    std::set<std::string> chosen;
    for (int draws = 0; draws < 32; ++draws)
    {
        chosen.insert(Reads("It does"));
        ASSERT_EQ(Controls().Act(Labelled("Draw")->Key, "again", {}), PropertyEditResult::Applied);
        Lab->Update(Document, Store);
    }
    EXPECT_EQ(chosen, (std::set<std::string>{ "leap", "wait" }));
}

TEST_F(SituationLabTest, AWayOutTakenBecauseATacticFoundNowhereIsShown)
{
    LookAtOneWith(R"("states": [
        { "name": "sneak", "tactics": [ { "name": "flank", "tactic": "asset://data/flank.sdata" } ],
          "exits": [ { "to": "rest", "on": "nothing_possible" } ] },
        { "name": "rest", "tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ],
          "exits": [ { "to": "sneak", "on": "done", "tactic": "wait" } ] } ])");
    EXPECT_EQ(Reads("It does"), "flank");
    Give("flank finds a place to go", "false");
    EXPECT_EQ(Reads("It does"), "wait");
    EXPECT_EQ(Reads("To rest, with nothing possible"), "taken");

    Give("flank finds a place to go", "true");
    Give("In state", "rest");
    Give("Running", "wait");
    EXPECT_EQ(Reads("It does"), "Goes on with wait");
    Give("Its ability", "Has just ended");
    EXPECT_EQ(Reads("To sneak, when wait is done"), "taken");
    EXPECT_EQ(Reads("It does"), "flank");
}

TEST_F(SituationLabTest, WhatCameOfItIsSaidInTheProfilesOwnParts)
{
    const auto exit = [](std::optional<std::size_t> state, std::size_t index) { return DecisionPart{ .State = state, .Exit = index }; };
    LookAtOneWith(R"("states": [
        { "name": "rest", "tactics": [], "exits": [ { "to": "sneak", "when": [ { "query": "decision.sees_target", "require": { "expect": true } } ] } ] },
        { "name": "sneak", "tactics": [ { "name": "flank", "tactic": "asset://data/flank.sdata" } ],
          "exits": [ { "to": "rest", "on": "nothing_possible" } ] } ],
        "from_any_state": [ { "to": "rest", "when": [ { "query": "decision.target_distance", "require": { "min": 90 } } ] },
                            { "to": "sneak", "on": "done", "tactic": "flank" },
                            { "to": "sneak", "when": [ { "query": "decision.target_distance", "require": { "min": 90 } } ] } ])");
    EXPECT_EQ(Lab->Moment(), (DecisionMoment{ .From = 0, .To = 0, .Taken = {}, .Does = "" }));
    const std::uint64_t still = Lab->Revision();
    Give(kFar, "1");
    EXPECT_EQ(Lab->Revision(), still) << "nothing else came of it";

    Give(kFar, "95");
    EXPECT_NE(Lab->Revision(), still);
    EXPECT_EQ(Lab->Moment(), (DecisionMoment{ .From = 0, .To = 1, .Taken = { exit(std::nullopt, 2) }, .Does = "flank" }))
        << "of those every state has, the first leads where it is already and the second waits for a tactic it does not list";

    Give(kFar, "1");
    Give(kSees, "Yes");
    EXPECT_EQ(Lab->Moment(), (DecisionMoment{ .From = 0, .To = 1, .Taken = { exit(0, 0) }, .Does = "flank" }));
    Give(kSees, "No");
    Lab->PutIn("sneak");
    Lab->Update(Document, Store);
    Give("flank finds a place to go", "false");
    EXPECT_EQ(Lab->Moment(), (DecisionMoment{ .From = 1, .To = 0, .Taken = { exit(1, 0) }, .Does = "" }));

    LookAtOneWith(R"("tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ])");
    EXPECT_FALSE(Lab->Moment().has_value()) << "it has no states to be in";
}

TEST_F(SituationLabTest, NotSeenItDecidesOnlyOnceTheProfileChanges)
{
    Lab->PutIn("angry");
    const std::optional<DecisionMoment> before = Lab->Moment();
    Lab->Update(Document, Store, false);
    EXPECT_EQ(Lab->Moment(), before);
    Lab->Update(Document, Store, true);
    EXPECT_NE(Lab->Moment(), before);
    Lab->Update(nullptr, Store, false);
    EXPECT_FALSE(Lab->Moment().has_value());
}

TEST_F(SituationLabTest, AStateNothingLeadsToIsAdvisedOn)
{
    EXPECT_TRUE(Lab->Advice().empty());
    LookAtOneWith(R"("states": [
        { "name": "rest", "tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ] },
        { "name": "lost", "tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ] } ])");
    EXPECT_EQ(Lab->Advice(), (std::vector<std::string>{ "nothing leads to state 'lost'" }));
}

TEST_F(SituationLabTest, OnlyATypeThatHoldsAProfileIsOne)
{
    EXPECT_EQ(DecisionProfileTypes(Assets.DataSchemas), (std::vector<std::string>{ "test.agent" }));
}
