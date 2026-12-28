// Rehearsing from the Kairo workspace: the card a person acts through, and rehearsals kept as tests.

#include "../support/RehearsedGraph.h"

#include "LogicWorkbench.h"
#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "data/DataDocument.h"
#include "properties/PropertyTree.h"
#include "rehearsal/KeptRehearsal.h"
#include "rehearsal/LogicRehearsalDesk.h"
#include "rehearsal/RehearsalCheck.h"
#include "rehearsal/RehearsalStage.h"
#include "replay/LogicReplayDesk.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/facets/SelectionFacet.h"

#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
class LogicRehearsalDeskTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Bench = std::make_unique<LogicWorkbench>(Project.Readings, Project.Store,
                                                 std::vector<std::filesystem::path>{ Project.Root });
        const auto open = [this](const std::string& asset) {
            std::string error;
            return Bench->Documents.OpenOrFocus(asset, error) != nullptr;
        };
        Replays = std::make_unique<LogicReplayDesk>(LogicReplayDesk::Host{
            .Workbench = *Bench,
            .Prompts = Prompts,
            .Folder = Project.Root / "recordings",
            .OpenGraph = open,
            .Reveal = [this](std::string_view key) { Bench->Reveal(key); },
        });
        Desk = std::make_unique<LogicRehearsalDesk>(LogicRehearsalDesk::Host{
            .Workbench = *Bench,
            .Replays = *Replays,
            .Prompts = Prompts,
            .Assets = Project.Assets,
            .Vocabulary = nullptr,
            .Folder = Kept,
            .OpenGraph = open,
        });
        Replays->Offer(Catalog, Context, Explorers);
        Desk->Offer(Catalog, Context, Explorers);
        ASSERT_TRUE(open(std::string(kTrial)));
        Do("logic.rehearsal.begin");
        ASSERT_NE(Desk->Rehearsed(), nullptr);
        ASSERT_EQ(Desk->Rehearsed()->Stage().Problem(), "");
    }

    void TearDown() override
    {
        Desk.reset();
        Replays.reset();
        Project.Sources.DiscardAll();
        Bench.reset();
    }

    void Frame(double seconds = 0.0)
    {
        if (Project.Store.PushWaiting())
            Desk->NoteContentChanged();
        Desk->Advance();
        Replays->Advance(seconds);
    }

    void Do(std::string_view action)
    {
        ASSERT_NE(Context.Find(action), nullptr) << action;
        ASSERT_TRUE(Context.Find(action)->TryInvoke()) << action;
        Frame();
    }

    struct Row
    {
        IPropertySource* Source = nullptr;
        PropertyNode Node = {};
    };
    // The first row on the card, at any depth, whose label holds `label`.
    Row RowOf(std::string_view label)
    {
        std::vector<PropertySection> sections;
        Desk->AppendSections(sections);
        for (const PropertySection& section : sections)
        {
            std::vector<PropertyNode> left = section.Source->Nodes();
            while (!left.empty())
            {
                PropertyNode node = std::move(left.front());
                left.erase(left.begin());
                if (node.Descriptor.Label.find(label) != std::string::npos)
                    return { .Source = section.Source, .Node = std::move(node) };
                left.insert(left.begin(), node.Children.begin(), node.Children.end());
            }
        }
        return {};
    }

    void Press(std::string_view label, std::string_view verb, std::string_view choice = {})
    {
        const Row row = RowOf(label);
        ASSERT_NE(row.Source, nullptr) << label;
        const auto& verbs = row.Node.Descriptor.Verbs;
        ASSERT_NE(std::ranges::find(verbs, verb, &PropertyVerb::Id), verbs.end()) << label << " offers no " << verb;
        ASSERT_EQ(row.Source->Act(row.Node.Key, verb, choice), PropertyEditResult::Applied) << label;
        Frame();
    }

    void Set(std::string_view label, std::string_view part, std::string_view value)
    {
        const Row row = RowOf(label);
        ASSERT_NE(row.Source, nullptr) << label;
        ASSERT_EQ(row.Source->CommitEdit(row.Node.Key + std::string(part), value), PropertyEditResult::Applied) << label;
        Frame();
    }

    void ToTheQuestion()
    {
        Press("plate is entered", "do");
        ASSERT_NE(LastState().find("trial"), std::string::npos) << "what came of it is there to see: " << LastState();
        for (int i = 0; i < 4 && RowOf("claims.held").Source == nullptr; ++i)
            Do("timeline.step_forward");
        ASSERT_NE(RowOf("claims.held").Source, nullptr);
    }

    void SayYes()
    {
        const std::size_t acts = Desk->Rehearsed()->Script().Acts.size();
        Set("claims.held", ".value", "true");
        ASSERT_EQ(Desk->Rehearsed()->Script().Acts.size(), acts) << "it is only being written";
        Press("claims.held", "answer");
    }

    void PlayToTheEnd()
    {
        ToTheQuestion();
        SayYes();
        Do("timeline.step_forward");
        Press("Holds movement.burst", "finish");
        Do("timeline.step_forward");
        ASSERT_EQ(Replays->IsWatching(*Desk->Rehearsed()), true);
    }

    void WinIsLost()
    {
        // Each state stays one that can be come to.
        EditTrialSteps([](JsonValue::Array& steps) {
            *steps[7].Find("go_to") = JsonValue("lost");
            *steps[8].Find("go_to") = JsonValue("won");
        });
    }
    void EditTrialSteps(const std::function<void(JsonValue::Array&)>& edit)
    {
        DataDocument* graph = Bench->Graph();
        JsonValue root = graph->CopyRoot();
        edit(root.Find("data")->Find("states")->AsArray()[1].Find("steps")->AsArray());
        graph->BeginEdit();
        graph->PreviewRoot(std::move(root));
        Project.Store.CommitEdit(*graph);
    }
    void CheckThemAll()
    {
        Desk->CheckAll();
        while (Desk->IsChecking())
            Frame();
    }

    [[nodiscard]] std::string LastState() const
    {
        std::string state;
        for (const RehearsedDeed& deed : RehearsedDeedsIn(Desk->Rehearsed()->Stage().Recording()))
            if (deed.Did == "entered_state")
                state = deed.At;
        return state;
    }

    RehearsedGraph Project;
    std::filesystem::path Kept = Project.Root / ".rehearsals";
    PromptQueue Prompts;
    ActionCatalog Catalog;
    ActionContext Context;
    ExplorerTable Explorers;
    std::unique_ptr<LogicWorkbench> Bench;
    std::unique_ptr<LogicReplayDesk> Replays;
    std::unique_ptr<LogicRehearsalDesk> Desk;
};
} // namespace

TEST_F(LogicRehearsalDeskTest, TheCardTakesItAllTheWay)
{
    PlayToTheEnd();
    EXPECT_NE(LastState().find("won"), std::string::npos) << LastState();
}

TEST_F(LogicRehearsalDeskTest, AVerbIsRefusedBeforeItIsAskedFor)
{
    Press("What it has done", "ahead", "inventory.take");
    const Row row = RowOf("inventory.take");
    ASSERT_NE(row.Source, nullptr);
    ASSERT_FALSE(row.Node.Descriptor.Verbs.front().ChoiceKeys.empty());
    Press("inventory.take", "refuse", row.Node.Descriptor.Verbs.front().ChoiceKeys.front());
    ToTheQuestion();
    SayYes();
    Do("timeline.step_forward");
    EXPECT_NE(LastState().find("lost"), std::string::npos) << LastState();
    Press("inventory.take, whatever", "accept");
    EXPECT_EQ(RowOf("inventory.take, whatever").Node.Descriptor.Verbs.front().Id, "refuse");
}

TEST_F(LogicRehearsalDeskTest, WhatWasDecidedAheadIsThereWhenItIsOpenedAgain)
{
    Press("What it asks", "ahead", "claims.held");
    SayYes();
    std::string error;
    ASSERT_TRUE(Desk->KeepAs("ahead", error)) << error;
    ASSERT_TRUE(Desk->Open(Kept / "ahead.rehearsal", error)) << error;
    Frame();
    ASSERT_NE(RowOf("claims.held, whatever").Source, nullptr);
    Press("claims.held, whatever", "leave_open");
    EXPECT_NE(RowOf("claims.held, whatever").Node.Descriptor.Label.find("not decided"), std::string::npos);
}

TEST_F(LogicRehearsalDeskTest, WhatIsDecidedForWhateverItIsGivenShowsOnEachQuestion)
{
    ToTheQuestion();
    const std::string exact = RowOf("claims.held").Node.Key;
    Press("What it asks", "ahead", "claims.held");
    ASSERT_NE(RowOf("claims.held, whatever").Node.Key, exact);
    Set("claims.held, whatever", ".value", "true");
    Press("claims.held, whatever", "answer");
    const PropertyNode row = RowOf("(as for whatever it is given)").Node;
    EXPECT_EQ(row.Key, exact);
    ASSERT_EQ(row.Descriptor.Verbs.size(), 1u);
    EXPECT_EQ(row.Descriptor.Verbs.front().Id, "answer") << "there is nothing of its own to leave open";
}

TEST_F(LogicRehearsalDeskTest, AnAnswerThatWasNotTakenIsNotDecided)
{
    RehearsalScript script = Desk->Rehearsed()->Script();
    script.Acts = { { .Tick = 1, .Kind = RehearsalActKind::Answers, .Of = "claims.held", .With = JsonValue("maybe") } };
    script.End = 1;
    Desk->Rehearse(std::move(script));
    Frame();
    EXPECT_NE(RowOf("claims.held, whatever").Node.Descriptor.Label.find("not decided"), std::string::npos);
}

TEST_F(LogicRehearsalDeskTest, AnotherRehearsalIsReplacedOnlyWhenAsked)
{
    std::string error;
    ASSERT_TRUE(Desk->KeepAs("first", error)) << error;
    ToTheQuestion();
    ASSERT_TRUE(Desk->KeepAs("second", error)) << error;
    const auto lengthOfFirst = [&] {
        const std::optional<KeptRehearsal> kept = LoadKeptRehearsal(Kept / "first.rehearsal", Project.Assets, error);
        return kept ? kept->Script.End : 0;
    };
    const std::uint64_t before = lengthOfFirst();
    Do("logic.rehearsal.keep");
    ASSERT_TRUE(Prompts.Answer("keep", "first"));
    ASSERT_NE(Prompts.Front(), nullptr) << "it asks first";
    EXPECT_TRUE(Prompts.Dismiss());
    EXPECT_EQ(lengthOfFirst(), before);
    Do("logic.rehearsal.keep");
    ASSERT_TRUE(Prompts.Answer("keep", "first"));
    EXPECT_TRUE(Prompts.Answer("replace"));
    EXPECT_GT(lengthOfFirst(), before);
    EXPECT_EQ(Prompts.Front(), nullptr);
    Do("logic.rehearsal.keep");
    ASSERT_TRUE(Prompts.Answer("keep", "first"));
    EXPECT_EQ(Prompts.Front(), nullptr) << "its own is written again without asking";
}

TEST_F(LogicRehearsalDeskTest, OneWhoseGraphDoesNotRunIsNotKept)
{
    Desk->Rehearsed()->SetOwnComponents({ "no.such" });
    std::string error;
    EXPECT_FALSE(Desk->KeepAs("broken", error));
    EXPECT_NE(error.find("no.such"), std::string::npos) << error;
    EXPECT_FALSE(std::filesystem::exists(Kept / "broken.rehearsal"));
}

TEST_F(LogicRehearsalDeskTest, LookingBackActsOnNothingUntilItGoesOnFromThere)
{
    PlayToTheEnd();
    const std::size_t acts = Desk->Rehearsed()->Script().Acts.size();
    Replays->GoToMoment(3);
    Frame();
    EXPECT_EQ(RowOf("Anything else").Source, nullptr);
    EXPECT_EQ(Desk->Rehearsed()->Script().Acts.size(), acts);
    Press("Looking back", "go_on");
    EXPECT_EQ(Desk->Rehearsed()->Now(), 3u);
    EXPECT_EQ(Desk->Rehearsed()->Script().Acts.size(), 1u);
    EXPECT_NE(RowOf("Anything else").Source, nullptr);
    EXPECT_NE(RowOf("claims.held").Source, nullptr) << "what it asked before can be answered before it asks again";
    Replays->GoToMoment(Desk->Rehearsed()->Now());
    Frame();
    Press("Looking back", "go_on");
    EXPECT_NE(RowOf("Anything else").Source, nullptr) << "from its last moment too";
}

TEST_F(LogicRehearsalDeskTest, PlayingRunsItOn)
{
    Do("timeline.play");
    Frame(0.1);
    EXPECT_EQ(Desk->Rehearsed()->Now(), 6u);
    Do("timeline.play");
    Frame(0.1);
    EXPECT_EQ(Desk->Rehearsed()->Now(), 6u);
}

TEST_F(LogicRehearsalDeskTest, AnotherRecordingEndsIt)
{
    Replays->Close();
    Frame();
    EXPECT_EQ(Desk->Rehearsed(), nullptr);
    EXPECT_EQ(RowOf("Anything else").Source, nullptr);
}

TEST_F(LogicRehearsalDeskTest, AnEditThatWasNotSavedIsCheckedWithNothingRehearsed)
{
    PlayToTheEnd();
    std::string error;
    ASSERT_TRUE(Desk->KeepAs("winning", error)) << error;
    Replays->Close();
    Frame();
    ASSERT_EQ(Desk->Rehearsed(), nullptr);
    WinIsLost();
    CheckThemAll();
    const std::string verdict = Desk->VerdictOn(Kept / "winning.rehearsal").value_or("never checked");
    EXPECT_NE(verdict.find("was expected"), std::string::npos) << verdict;
}

TEST_F(LogicRehearsalDeskTest, AnEditThatWasNotSavedIsThereForEveryCheckAndAfterThem)
{
    PlayToTheEnd();
    std::string error;
    ASSERT_TRUE(Desk->KeepAs("one", error)) << error;
    ASSERT_TRUE(Desk->KeepAs("two", error)) << error;
    const RehearsalScript script = Desk->Rehearsed()->Script();
    Replays->Close();
    Frame();
    WinIsLost();
    for (int time = 1; time <= 2; ++time)
    {
        CheckThemAll();
        EXPECT_NE(Desk->VerdictOn(Kept / "one.rehearsal"), "") << "time " << time;
        EXPECT_NE(Desk->VerdictOn(Kept / "two.rehearsal"), "") << "time " << time;
    }
    Desk->Rehearse(script);
    EXPECT_NE(LastState().find("lost"), std::string::npos) << LastState();
}

TEST_F(LogicRehearsalDeskTest, AVerbThatIsGivenSomethingElseIsNoticed)
{
    PlayToTheEnd();
    std::string error;
    ASSERT_TRUE(Desk->KeepAs("taking", error)) << error;
    EditTrialSteps([](JsonValue::Array& steps) {
        *steps[3].Find("arguments")->Find("into")->Find("slot") = JsonValue("plate");
    });
    Frame();
    ASSERT_NE(LastState().find("won"), std::string::npos) << "it goes the same way: " << LastState();
    CheckThemAll();
    const std::string verdict = Desk->VerdictOn(Kept / "taking.rehearsal").value_or("never checked");
    EXPECT_NE(verdict.find("asked for inventory.take"), std::string::npos) << verdict;
}

TEST_F(LogicRehearsalDeskTest, CheckingThemOpensTheListThatTellsHowTheyWent)
{
    Do("logic.rehearsal.check");
    EXPECT_EQ(Explorers.TakeAsked(), "logic_rehearsals");
}

TEST_F(LogicRehearsalDeskTest, TheCardSaysWhichGraphIsRehearsed)
{
    EXPECT_EQ(RowOf("Rehearses").Node.Value, "trial.sdata");
}

TEST_F(LogicRehearsalDeskTest, OneThatIsKeptIsExpectedToGoTheSameWay)
{
    PlayToTheEnd();
    std::string error;
    EXPECT_FALSE(Desk->KeepAs("../elsewhere", error));
    ASSERT_TRUE(Desk->KeepAs("winning", error)) << error;
    const std::filesystem::path file = Kept / "winning.rehearsal";
    CheckThemAll();
    EXPECT_EQ(Desk->VerdictOn(file), "");

    WinIsLost();
    Frame();
    EXPECT_NE(LastState().find("lost"), std::string::npos) << "what is rehearsed follows the graph: " << LastState() << Desk->Rehearsed()->Stage().Problem();
    CheckThemAll();
    ASSERT_TRUE(Desk->VerdictOn(file).has_value());
    EXPECT_NE(Desk->VerdictOn(file)->find("was expected"), std::string::npos) << *Desk->VerdictOn(file);

    ASSERT_TRUE(Desk->Open(file, error)) << error;
    EXPECT_NE(LastState().find("lost"), std::string::npos);
}

TEST(KeptRehearsal, TellsTheFirstThingThatIsDifferent)
{
    constexpr double kTick = 1.0 / 60.0;
    const std::vector<RehearsedDeed> kept{ { .Tick = 0, .Asset = "a", .At = "states/a", .Did = "entered_state" },
                                           { .Tick = 60, .Asset = "a", .At = "states/b", .Did = "entered_state" } };
    std::vector<RehearsedDeed> did = kept;
    EXPECT_EQ(FirstDifference(kept, did, kTick), "");
    did.back().Tick = 90;
    EXPECT_EQ(FirstDifference(kept, did, kTick), "states/b entered_state at 1.500 s, where states/b entered_state at 1.000 s was expected");
    did.pop_back();
    EXPECT_EQ(FirstDifference(kept, did, kTick), "states/b entered_state at 1.000 s: this did not happen");
    EXPECT_EQ(FirstDifference(did, kept, kTick), "states/b entered_state at 1.000 s: nothing more was expected");
    did = kept;
    did.back().Failed = true;
    EXPECT_NE(FirstDifference(kept, did, kTick).find("(failed)"), std::string::npos);
    did = kept;
    did.back().Each = JsonValue(JsonValue::Array{ JsonValue(1) });
    EXPECT_NE(FirstDifference(kept, did, kTick), "") << "another turn of a loop";
    did = kept;
    did.back().Label = "waves/far";
    const std::string elsewhere = FirstDifference(kept, did, kTick);
    EXPECT_NE(elsewhere.find("in waves/far, a"), std::string::npos) << "another use of the same graph: " << elsewhere;
    did = kept;
    did.back() = { .Tick = 60, .Did = "asked", .Verb = RehearsedCall{ .Name = "v", .Given = "target gate" } };
    EXPECT_EQ(FirstDifference(kept, did, kTick),
              "the graph asked for v (target gate) at 1.000 s, where states/b entered_state at 1.000 s was expected");
}

TEST(KeptRehearsal, NothingIsHeldAgainstARecordingThatIsNotWhole)
{
    const auto read = [](PlayRecordingWriter& writer) {
        PlayRecordingReader reader;
        reader.Read(writer.Take());
        return WhyNotWhole(reader);
    };
    PlayRecordingWriter writer(1.0 / 60.0);
    writer.Reach(1);
    EXPECT_EQ(read(writer), "");
    PlayRecordingWriter losing(1.0 / 60.0);
    losing.AddLost("logic.graph", 3);
    EXPECT_NE(read(losing).find("3 things"), std::string::npos);
    PlayRecordingWriter full(1.0 / 60.0);
    full.CutShort("it is full");
    EXPECT_NE(read(full).find("it is full"), std::string::npos);
}

TEST(KeptRehearsal, ReadsBackAllThatIsExpected)
{
    const LiftGraphContent project;
    const KeptRehearsal kept{ .Script = { .Graph = "asset://a.sdata",
                                          .TickRate = 30.0,
                                          .Components = { { "self", { "a", "b" } } },
                                          .OwnComponents = { "c" },
                                          .Acts = { { .Tick = 3, .Kind = RehearsalActKind::Accepts, .Of = "v", .Given = "" },
                                                    { .Tick = 3, .Kind = RehearsalActKind::Accepts, .Of = "v" } },
                                          .End = 9 },
                              .Expects = { { .Tick = 1, .Did = "refuses", .Failed = true },
                                           { .Tick = 2, .Did = "asked", .Verb = RehearsedCall{ .Name = "v", .Given = "target gate" } },
                                           { .Tick = 2, .Did = "asked", .Verb = RehearsedCall{ .Name = "v", .Given = "" } },
                                           { .Tick = 2, .Asset = "asset://a.sdata", .Label = "far", .At = "states/a",
                                             .Did = "ran_step", .Each = JsonValue(JsonValue::Array{ JsonValue(1) }) } } };
    std::string error;
    const std::optional<KeptRehearsal> read =
        ParseKeptRehearsal(KeptRehearsalText(kept, project.Assets.Registry), project.Assets.Registry, error);
    ASSERT_TRUE(read) << error;
    EXPECT_EQ(read->Expects, kept.Expects);
    EXPECT_EQ(read->Script.TickRate, 30.0);
    EXPECT_EQ(read->Script.Components, kept.Script.Components) << "a slot may be called what the graph's own entity is";
    EXPECT_EQ(read->Script.OwnComponents, kept.Script.OwnComponents);
    ASSERT_EQ(read->Script.Acts.size(), 2u);
    EXPECT_EQ(read->Script.Acts[0].Given, "");
    EXPECT_EQ(read->Script.Acts[1].Given, std::nullopt);
}

TEST(KeptRehearsal, AnotherVersionAndNoRehearsalAreRefused)
{
    const LiftGraphContent project;
    std::string error;
    EXPECT_FALSE(ParseKeptRehearsal(R"({ "type": "logic.graph" })", project.Assets.Registry, error));
    EXPECT_FALSE(ParseKeptRehearsal(R"({ "type": "logic.rehearsal", "version": 2 })", project.Assets.Registry, error));
    EXPECT_NE(error.find("version 1"), std::string::npos) << error;
    EXPECT_FALSE(ParseKeptRehearsal(R"({ "type": "logic.rehearsal", "version": 1, "graph": "asset://a.sdata", "end": 36001 })",
                                    project.Assets.Registry, error))
        << "longer than any rehearsal";
    const auto isRead = [&](std::string_view rest) {
        const std::string text = R"({ "type": "logic.rehearsal", "version": 1, "graph": "asset://a.sdata", "end": 5, )";
        return ParseKeptRehearsal(text + std::string(rest) + " }", project.Assets.Registry, error).has_value();
    };
    EXPECT_TRUE(isRead(R"("expects": [])")) << error;
    EXPECT_FALSE(isRead(R"("acts": [])")) << "with nothing to hold it to";
    EXPECT_FALSE(isRead(R"("expects": [{ "did": "ended" }])"));
    EXPECT_FALSE(isRead(R"("expects": [], "acts": [{ "tick": 6, "act": "does" }])")) << "after its end";
    EXPECT_FALSE(isRead(R"("expects": [], "tick_rate": 0)"));
    EXPECT_TRUE(isRead(R"("expects": [], "acts": [{ "tick": 1, "act": "completes", "of": "v", "with": 2 }])")) << error;
    EXPECT_FALSE(isRead(R"("expects": [], "acts": [{ "tick": 1, "act": "completes", "of": "v", "with": "two" }])"));
    EXPECT_FALSE(isRead(R"("expects": [], "acts": [{ "tick": 1, "act": "completes", "of": "v", "with": 0 }])"));
}
