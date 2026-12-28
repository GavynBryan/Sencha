// A graph rehearsed with no level: what it asks is for a person to answer, and what it did is a recording.

#include "../support/RehearsedGraph.h"

#include "data/DataDocument.h"
#include "preview/PreviewWorld.h"
#include "rehearsal/KeptRehearsal.h"
#include "rehearsal/LogicRehearsal.h"

#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <physics/components/CharacterController.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kPlateEntered = R"({ "announce": "sensor.enter", "at": { "slot": "plate" }, "with": { "activator": { "slot": "gates 1" } } })";

RehearsalAct Does(std::string_view command)
{
    return { .Kind = RehearsalActKind::Does, .With = *JsonParse(command) };
}

class LogicRehearsalTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        std::string error;
        ASSERT_NE(Project.Store.Open(kTrial, error), nullptr) << error;
        Rehearsal = std::make_unique<LogicRehearsal>(Project.Assets, nullptr, RehearsalScript{ .Graph = std::string(kTrial) });
        ASSERT_EQ(Rehearsal->Stage().Problem(), "");
    }

    [[nodiscard]] std::string State() const
    {
        std::string state;
        for (const PlayRecord& record : Rehearsal->Stage().Recording().Records())
            if (record.Did == "entered_state")
                state = record.At.substr(record.At.find('{') + 1, record.At.find('}') - record.At.find('{') - 1);
        return state;
    }
    // What the last act came to.
    [[nodiscard]] std::string LastSaid() const
    {
        std::string said;
        for (const PlayRecord& record : Rehearsal->Stage().Recording().Records())
            if (Rehearsal->Stage().Recording().Lanes()[record.Lane].Kind == kRehearsalLane)
                said = record.Says;
        return said;
    }
    [[nodiscard]] std::vector<std::string> Everything() const
    {
        std::vector<std::string> lines;
        for (const PlayRecord& record : Rehearsal->Stage().Recording().Records())
            lines.push_back(std::format("{} {} {} {}", record.Tick, record.Did, record.At, record.Says));
        return lines;
    }

    void Now(RehearsalAct act) { Rehearsal->Act({ std::move(act) }); }
    // To where it asks its question.
    void ToTheQuestion()
    {
        Now(Does(kPlateEntered));
        for (int i = 0; i < 4 && Rehearsal->Stage().Queries().AskedSoFar().All().empty(); ++i)
            (void)Rehearsal->GoOnToNext();
        ASSERT_EQ(Rehearsal->Stage().Queries().AskedSoFar().All().size(), 1u);
    }
    void Answer(bool yes)
    {
        Now({ .Kind = RehearsalActKind::Answers, .Of = "claims.held",
              .Given = Rehearsal->Stage().Queries().AskedSoFar().All().front().Call.Given,
              .With = JsonValue(JsonValue::Object{ { "const", JsonValue(yes) } }) });
        (void)Rehearsal->GoOnToNext();
    }

    RehearsedGraph Project;
    std::unique_ptr<LogicRehearsal> Rehearsal;
};
} // namespace

TEST_F(LogicRehearsalTest, FillsItsSlotsAndTellsWhatWouldBringItOn)
{
    std::vector<std::string> labels;
    for (const EntitySlot& standIn : Rehearsal->Stage().StandIns().All())
        labels.push_back(standIn.Key);
    EXPECT_EQ(labels, (std::vector<std::string>{ "self", "plate", "gates 1", "gates 2", "spare" }));
    EXPECT_EQ(State(), "quiet");
    const std::vector<JsonValue> could = Rehearsal->Stage().CouldHappen();
    ASSERT_EQ(could.size(), 1u);
    EXPECT_EQ(could.front().TextOr("announce"), "sensor.enter");
    EXPECT_EQ(could.front().Find("at")->TextOr("slot"), "plate");
    Now({ .Kind = RehearsalActKind::Does, .With = could.front() });
    Rehearsal->GoOn(1);
    EXPECT_EQ(State(), "trial") << "what could happen brings it on as it is offered: " << LastSaid();

    Rehearsal->SetCount("gates", 9);
    Rehearsal->SetCount("plate", 0);
    Rehearsal->SetCount("spare", 0);
    EXPECT_EQ(Rehearsal->Stage().StandIns().All().size(), 6u) << "no more than the slot takes, and no fewer than it needs";
}

TEST_F(LogicRehearsalTest, GoesWhereItsAnswersTakeIt)
{
    ToTheQuestion();
    EXPECT_EQ(State(), "trial");
    EXPECT_FALSE(Rehearsal->GoOnToNext()) << "nobody has said, and nothing is guessed";
    Answer(false);
    EXPECT_TRUE(Rehearsal->Stage().Verbs().Held().empty());
    Answer(true);
    ASSERT_EQ(Rehearsal->Stage().Verbs().Held().size(), 1u);
    EXPECT_EQ(Rehearsal->Stage().StandIns().All().back().Key, "inventory.take") << "whom the verb answers with";
    Now({ .Kind = RehearsalActKind::Completes, .Of = "movement.burst" });
    (void)Rehearsal->GoOnToNext();
    EXPECT_EQ(State(), "won");
}

TEST_F(LogicRehearsalTest, AVerbRefusesForAReasonItHas)
{
    ToTheQuestion();
    Now({ .Kind = RehearsalActKind::Refuses, .Of = "inventory.take", .With = JsonValue("bored") });
    EXPECT_NE(LastSaid().find("'bored' is no reason"), std::string::npos) << LastSaid();
    const std::string reason = [&] {
        const VerbRegistry& verbs = *FindVerbRegistry(Rehearsal->Stage().Entities());
        return verbs.Get(verbs.Find("inventory.take"))->Refusals.front().Name;
    }();
    Now({ .Kind = RehearsalActKind::Refuses, .Of = "inventory.take", .With = JsonValue(reason) });
    Answer(true);
    EXPECT_EQ(State(), "lost");
}

TEST_F(LogicRehearsalTest, WhatAPersonDoesHappensToTheStandIns)
{
    ToTheQuestion();
    Now({ .Kind = RehearsalActKind::Answers, .Of = "claims.held", .With = JsonValue(true) });
    (void)Rehearsal->GoOnToNext();
    Now({ .Kind = RehearsalActKind::Fails, .Of = "movement.burst" });
    (void)Rehearsal->GoOnToNext();
    ASSERT_EQ(State(), "lost");
    Now(Does(R"({ "verb": "tags.grant", "arguments": { "target": { "slot": "plate" }, "tag": { "tag": "Lift.Called" } } })"));
    (void)Rehearsal->GoOnToNext();
    EXPECT_EQ(State(), "quiet") << LastSaid();
}

TEST_F(LogicRehearsalTest, OneThatEndsIsGone)
{
    ToTheQuestion();
    Now({ .Kind = RehearsalActKind::Refuses, .Of = "inventory.take",
          .With = JsonValue([&] {
              const VerbRegistry& verbs = *FindVerbRegistry(Rehearsal->Stage().Entities());
              return verbs.Get(verbs.Find("inventory.take"))->Refusals.front().Name;
          }()) });
    Answer(true);
    ASSERT_EQ(State(), "lost");
    Now(Does(R"({ "verb": "entity.destroy", "arguments": { "entity": { "slot": "plate" } } })"));
    (void)Rehearsal->GoOnToNext();
    EXPECT_EQ(Rehearsal->Stage().Recording().Records().back().Did, "ended") << LastSaid();
}

TEST_F(LogicRehearsalTest, GoingBackUndoesWhatCameAfter)
{
    ToTheQuestion();
    const std::uint64_t asked = Rehearsal->Now();
    Answer(true);
    ASSERT_EQ(Rehearsal->Script().Acts.size(), 2u);
    (void)Rehearsal->ReadOn();
    const std::size_t told = Rehearsal->Recording().Records().size();
    Rehearsal->GoBackTo(asked);
    EXPECT_EQ(Rehearsal->Recording().Records().size(), told) << "whoever shows it has places in it";
    EXPECT_LT(Rehearsal->Stage().Recording().Records().size(), told);
    EXPECT_EQ(Rehearsal->Now(), asked);
    EXPECT_EQ(Rehearsal->Script().Acts.size(), 1u);
    Now({ .Kind = RehearsalActKind::Answers, .Of = "claims.held", .With = JsonValue(false) });
    EXPECT_EQ(Rehearsal->Script().Acts.size(), 2u);
    EXPECT_TRUE(Rehearsal->Stage().Verbs().AskedSoFar().All().empty());
    EXPECT_EQ(Rehearsal->ReadOn(), PlayRecordingFeed::Added::Another);
    EXPECT_EQ(Rehearsal->ReadOn(), PlayRecordingFeed::Added::Nothing);
    Now(Does(kPlateEntered));
    EXPECT_EQ(Rehearsal->ReadOn(), PlayRecordingFeed::Added::More) << "going on from its end runs nothing again";
}

TEST_F(LogicRehearsalTest, TheSameActsAlwaysGoTheSameWay)
{
    ToTheQuestion();
    Answer(true);
    const std::vector<std::string> once = Everything();
    std::vector<std::string> problems;
    RehearsalScript kept;
    ASSERT_TRUE(ReadRehearsalScript(RehearsalScriptJson(Rehearsal->Script()), kept, problems));
    Rehearsal->Begin(std::move(kept));
    EXPECT_EQ(Everything(), once);
}

TEST_F(LogicRehearsalTest, KeepsItsPlaceWhileTheGraphIsBroken)
{
    ToTheQuestion();
    const std::uint64_t place = Rehearsal->Now();
    std::string error;
    DataDocument* graph = Project.Store.Open(kTrial, error);
    ASSERT_NE(graph, nullptr);
    const auto edit = [&](JsonValue root) {
        graph->BeginEdit();
        graph->PreviewRoot(std::move(root));
        Project.Store.CommitEdit(*graph);
        (void)Project.Store.PushWaiting();
        Rehearsal->RunAgain();
    };
    const JsonValue whole = graph->CopyRoot();
    JsonValue broken = whole;
    // Read as a graph, and naming a verb there is none of.
    *broken.Find("data")->Find("states")->AsArray()[1].Find("steps")->AsArray()[3].Find("verb") = JsonValue("inventory.nothing");
    edit(std::move(broken));
    EXPECT_NE(Rehearsal->Stage().Problem().find("inventory.nothing"), std::string::npos) << Rehearsal->Stage().Problem();
    EXPECT_EQ(Rehearsal->Now(), 0u);
    edit(whole);
    EXPECT_EQ(Rehearsal->Stage().Problem(), "");
    EXPECT_EQ(Rehearsal->Now(), place);
    EXPECT_EQ(State(), "trial");
}

TEST_F(LogicRehearsalTest, AGraphThatDidNotLoadRunsOnceItsFileIsMended)
{
    Project.Write("graphs/mended.sdata", LogicGraphDocument(R"({ "states": 7 })"));
    Project.Discover();
    LogicRehearsal mended(Project.Assets, nullptr, RehearsalScript{ .Graph = "asset://graphs/mended.sdata" });
    ASSERT_NE(mended.Stage().Problem(), "");
    Project.Write("graphs/mended.sdata", LogicGraphDocument(R"({ "states": [{ "key": "on" }] })"));
    mended.RunAgain();
    EXPECT_EQ(mended.Stage().Problem(), "");
}

TEST_F(LogicRehearsalTest, StartingOverWhileTheGraphIsBrokenStartsAtItsBeginning)
{
    ToTheQuestion();
    ASSERT_GT(Rehearsal->Script().End, 0u);
    Rehearsal->SetComponents("plate", { "no.such" });
    ASSERT_NE(Rehearsal->Stage().Problem(), "");
    Rehearsal->StartOver();
    Rehearsal->SetComponents("plate", {});
    EXPECT_EQ(Rehearsal->Stage().Problem(), "");
    EXPECT_EQ(Rehearsal->Now(), 0u);
}

TEST_F(LogicRehearsalTest, GoesNoFurtherThanItsLongest)
{
    Rehearsal->GoOn(kLongestRehearsal - 2);
    Now(Does(kPlateEntered));
    ASSERT_EQ(Rehearsal->Now(), kLongestRehearsal - 1);
    EXPECT_TRUE(Rehearsal->CanGoOn());
    (void)Rehearsal->GoOnToNext();
    EXPECT_FALSE(Rehearsal->CanGoOn());
    EXPECT_EQ(Rehearsal->Now(), kLongestRehearsal);
    Now(Does(kPlateEntered));
    EXPECT_TRUE(Rehearsal->Script().Acts.size() == 1u) << "there is no tick left to do it in";
}

TEST_F(LogicRehearsalTest, WhatIsDoneTogetherWithTheLastLeavesTheRestAsItWas)
{
    ToTheQuestion();
    const std::uint64_t place = Rehearsal->Now();
    Rehearsal->ActTogether({ { .Kind = RehearsalActKind::Answers, .Of = "claims.held", .With = JsonValue(true) },
                             Does(kPlateEntered) });
    EXPECT_EQ(Rehearsal->Now(), place);
    ASSERT_EQ(Rehearsal->Script().Acts.size(), 3u);
    EXPECT_EQ(Rehearsal->Script().Acts.back().Tick, Rehearsal->Script().Acts.front().Tick);
}

TEST_F(LogicRehearsalTest, WhatIsAcceptedComesBeforeARefusalOfWhateverItIsGiven)
{
    Now({ .Kind = RehearsalActKind::Refuses, .Of = "inventory.take", .With = JsonValue("missing") });
    Now({ .Kind = RehearsalActKind::Accepts, .Of = "inventory.take", .Given = "pickup plate, into spare" });
    ToTheQuestion();
    Answer(true);
    EXPECT_EQ(State(), "trial");
    ASSERT_EQ(Rehearsal->Stage().Verbs().AskedSoFar().All().front().Call.Given, "pickup plate, into spare");
    EXPECT_FALSE(Rehearsal->Stage().Verbs().Held().empty());
}

TEST_F(LogicRehearsalTest, AnActThatComesToNothingIsAmongWhatItDid)
{
    Now({ .Kind = RehearsalActKind::Refuses, .Of = "inventory.take", .With = JsonValue("bored") });
    const std::vector<RehearsedDeed> deeds = RehearsedDeedsIn(Rehearsal->Stage().Recording());
    ASSERT_FALSE(deeds.empty());
    EXPECT_EQ(deeds.back().Did, "refuses");
    EXPECT_TRUE(deeds.back().Failed);
    Now(Does(R"({ "announce": "sensor.enter", "with": { "activator": { "slot": "plate" } } })"));
    EXPECT_EQ(RehearsedDeedsIn(Rehearsal->Stage().Recording()).size(), deeds.size())
        << "with no place it happens at the graph's own entity: " << LastSaid();
}

TEST_F(LogicRehearsalTest, StandInsAreSomewhereAndHaveWhatTheyAreGiven)
{
    const RehearsalStandIns& standIns = Rehearsal->Stage().StandIns();
    const World& world = Rehearsal->Stage().Entities();
    const EntityId plate = standIns.All()[1].Entities.front().Entity;
    EXPECT_TRUE(world.HasComponent<WorldTransform>(plate)) << "a direction may be in its frame";
    EXPECT_FALSE(world.HasComponent<CharacterController>(plate));
    const std::string controller = "sencha.physics.character_controller";
    ASSERT_TRUE(standIns.CanGive(controller));
    Rehearsal->SetComponents("plate", { controller });
    const RehearsalStage& again = Rehearsal->Stage();
    EXPECT_TRUE(again.Entities().HasComponent<CharacterController>(again.StandIns().All()[1].Entities.front().Entity));
    EXPECT_FALSE(again.Entities().HasComponent<CharacterController>(again.StandIns().All()[0].Entities.front().Entity));
    Rehearsal->SetOwnComponents({ controller });
    const RehearsalStage& own = Rehearsal->Stage();
    EXPECT_TRUE(own.Entities().HasComponent<CharacterController>(own.StandIns().All()[0].Entities.front().Entity));
    Rehearsal->SetComponents("plate", { "no.such" });
    EXPECT_NE(Rehearsal->Stage().Problem().find("no.such"), std::string::npos) << Rehearsal->Stage().Problem();
}

TEST_F(LogicRehearsalTest, ATickIsAsLongAsTheGamesOwn)
{
    const auto tickOfTheQuestion = [&](double rate) {
        Rehearsal->Begin({ .Graph = std::string(kTrial), .TickRate = rate });
        ToTheQuestion();
        return Rehearsal->Now();
    };
    const std::uint64_t usual = tickOfTheQuestion(60.0);
    const std::uint64_t twice = tickOfTheQuestion(120.0);
    EXPECT_NEAR(static_cast<double>(twice - usual), 30.0, 1.0) << "half a second is 30 ticks more";
}

TEST(RehearsedCall, OneThatIsGivenNothingIsNotOneThatIsGivenAnything)
{
    const RehearsedCall any{ .Name = "burst" };
    const RehearsedCall bare{ .Name = "burst", .Given = "" };
    const RehearsedCall aimed{ .Name = "burst", .Given = "target gate" };
    EXPECT_TRUE(any.Covers(aimed));
    EXPECT_TRUE(any.Covers(bare));
    EXPECT_TRUE(bare.Covers(bare));
    EXPECT_FALSE(bare.Covers(aimed));
    DecisionsByCall<int> decisions;
    decisions.Decide(bare, 1);
    EXPECT_EQ(decisions.For(aimed), nullptr);
    decisions.Decide(any, 2);
    EXPECT_EQ(*decisions.For(aimed), 2);
    EXPECT_EQ(*decisions.For(bare), 1);
    EXPECT_EQ(decisions.ForJust(aimed), nullptr);
}

TEST(RehearsedCallList, TellsThatThereWereMoreThanItKeeps)
{
    struct Entry
    {
        RehearsedCall Call;
    };
    RehearsedCallList<Entry> calls;
    for (std::size_t i = 0; i < RehearsedCallList<Entry>::kMost; ++i)
        ASSERT_NE(calls.Note({ .Call = { .Name = std::to_string(i) } }), nullptr);
    EXPECT_FALSE(calls.HadMore());
    EXPECT_NE(calls.Note({ .Call = { .Name = "0" } }), nullptr) << "one it has is not one more";
    EXPECT_FALSE(calls.HadMore());
    EXPECT_EQ(calls.Note({ .Call = { .Name = "another" } }), nullptr);
    EXPECT_TRUE(calls.HadMore());
    EXPECT_EQ(calls.All().size(), RehearsedCallList<Entry>::kMost);
}

namespace
{
// Every verb there is, stood in for.
struct StoodInVerbs
{
    RehearsedGraph Project;
    PreviewWorld World{ Project.Assets, nullptr, 60.0 };
    RehearsalStandIns StandIns{ World.Entities() };
    LogicStepEnvironment Environment =
        LogicStepEnvironmentOf(World.Entities(), &Project.Assets.Registry, &Project.Assets.DataAssets);
    RehearsedValues Values{ World.Entities(), Environment, StandIns };
    RehearsedVerbs Verbs{ StandIns, Values, World.Verbs() };

    [[nodiscard]] VerbId Named(std::string_view verb) { return World.Verbs().Registry().Find(verb); }
};
} // namespace

TEST(RehearsedVerbs, OnesThatMakeTooManyAnswerWithNobody)
{
    StoodInVerbs stoodIn;
    const AuthoredArguments nothing;
    AuthoredValue taken;
    VerbInvocation take;
    take.Verb = stoodIn.Named("inventory.take");
    take.Arguments = &nothing;
    take.Result = &taken;
    for (std::size_t made = 0; made < RehearsedVerbs::kMostMade; ++made)
        ASSERT_TRUE(stoodIn.Verbs.Invoke(take).Accepted());
    EXPECT_FALSE(stoodIn.Verbs.WantedToMakeMore());
    EXPECT_NE(stoodIn.StandIns.TextOf(taken), "nobody");
    EXPECT_TRUE(stoodIn.Verbs.Invoke(take).Accepted());
    EXPECT_TRUE(stoodIn.Verbs.WantedToMakeMore());
    EXPECT_EQ(stoodIn.StandIns.TextOf(taken), "nobody");
    EXPECT_EQ(stoodIn.StandIns.All().size(), RehearsedVerbs::kMostMade);
}

TEST(RehearsedVerbs, AHoldToldWhatItHasIsNotAskedForAgain)
{
    StoodInVerbs stoodIn;
    const AuthoredArguments nothing;
    VerbInvocation hold;
    hold.Verb = stoodIn.Named("movement.burst");
    hold.Arguments = &nothing;
    hold.Owner.Key = 1;
    hold.Step = LeaseStep::Acquire;
    (void)stoodIn.Verbs.Invoke(hold);
    EXPECT_EQ(stoodIn.Verbs.TakeAsked().size(), 1u);
    hold.Step = LeaseStep::Update;
    (void)stoodIn.Verbs.Invoke(hold);
    EXPECT_TRUE(stoodIn.Verbs.TakeAsked().empty());
}

TEST(RehearsedVerbs, OneOfSeveralHoldsThatAreTheSameEndsAlone)
{
    StoodInVerbs stoodIn;
    RehearsedVerbs& verbs = stoodIn.Verbs;
    const VerbId burst = stoodIn.Named("movement.burst");
    const AuthoredArguments nothing;
    for (std::uint64_t key : { 1, 2, 3 })
    {
        VerbInvocation acquire;
        acquire.Verb = burst;
        acquire.Arguments = &nothing;
        acquire.Step = LeaseStep::Acquire;
        acquire.Owner.Key = key;
        (void)verbs.Invoke(acquire);
    }
    ASSERT_EQ(verbs.Held().size(), 3u);
    const RehearsedCall call = verbs.Held().front().Call;
    EXPECT_TRUE(verbs.Settle(call, 2, LeaseStanding::Completed));
    EXPECT_EQ(verbs.Held()[1].Stands, LeaseStanding::Completed);
    EXPECT_EQ(verbs.Held()[0].Stands, LeaseStanding::Held);
    EXPECT_TRUE(verbs.Settle(call, std::nullopt, LeaseStanding::Failed));
    EXPECT_EQ(verbs.Held()[1].Stands, LeaseStanding::Completed) << "one that has ended stays as it did";
    EXPECT_EQ(verbs.Held()[2].Stands, LeaseStanding::Failed);
    EXPECT_FALSE(verbs.Settle(call, std::nullopt, LeaseStanding::Failed));
}
