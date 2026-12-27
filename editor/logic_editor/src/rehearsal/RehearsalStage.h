#pragma once

#include "preview/PreviewWorld.h"
#include "rehearsal/RehearsalScript.h"
#include "rehearsal/RehearsalStandIns.h"
#include "rehearsal/RehearsedQueries.h"
#include "rehearsal/RehearsedValues.h"
#include "rehearsal/RehearsedVerbs.h"
#include "vocabulary/AuthoringNames.h"

#include <authored/AuthoredEventDispatcher.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LogHistory.h>
#include <core/logging/LoggingProvider.h>
#include <logic/VerbSequenceRunner.h>
#include <logic/graph/LogicGraphWaiting.h>
#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingWriter.h>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class LogicGraphSystem;
struct RuntimeAssets;

// The kind of lane in which a rehearsal records what was done to the graph.
inline constexpr std::string_view kRehearsalLane = "logic.rehearsal";
// The kind of lane in which it records each verb that was stood in for, and with what; members of PlayRecord::More.
inline constexpr std::string_view kRehearsedVerbLane = "logic.rehearsal.verb";
inline constexpr std::string_view kRehearsedVerbOf = "of";
inline constexpr std::string_view kRehearsedVerbGiven = "given";

// One run of a script from tick zero: the game's own graph system in a World with no level, whose verbs and queries
// are stood in for. docs/editor/kairo-workspace.md, "Rehearsing".
class RehearsalStage
{
public:
    // `vocabulary` as PreviewWorld takes it.
    RehearsalStage(RuntimeAssets& assets, const std::function<void(World&)>& vocabulary, const RehearsalScript& script);
    ~RehearsalStage();
    RehearsalStage(const RehearsalStage&) = delete;
    RehearsalStage& operator=(const RehearsalStage&) = delete;

    // `acts` are done, and then the graph runs. Ticks are run in order, from zero.
    void Run(std::uint64_t tick, std::span<const RehearsalAct> acts);

    // Why the graph does not run; empty while it does.
    [[nodiscard]] const std::string& Problem() const { return WhyNot; }
    [[nodiscard]] const PlayRecordingReader& Recording() const { return Recorded; }

    [[nodiscard]] const World& Entities() const { return Preview.Entities(); }
    [[nodiscard]] const RehearsalStandIns& StandIns() const { return Cast; }
    [[nodiscard]] const RehearsedVerbs& Verbs() const { return *StoodInVerbs; }
    [[nodiscard]] const RehearsedQueries& Queries() const { return *StoodInQueries; }
    // Null while there is none to run.
    [[nodiscard]] const LogicGraphDesc* Graph() const { return Desc.get(); }
    // What a person's commands and values may name: what the World declares, and each stand-in as a slot.
    [[nodiscard]] AuthoringNames Names() const;
    // The events that would bring the graph on if they happened now, each as the command that announces it. Finding
    // out asks the graph's own questions, which Queries then has among those that were asked.
    [[nodiscard]] std::vector<JsonValue> CouldHappen();
    // One line for each thing it waits for, found out as for CouldHappen.
    [[nodiscard]] std::vector<std::string> Waits();

private:
    void PlaceGraph(const RehearsalScript& script);
    EntityId MakeStandIn(std::string_view label, std::span<const std::string> components);
    // None while it cannot be told where it would have to happen.
    [[nodiscard]] std::optional<JsonValue> AnnouncementOf(const LogicGraphListening& listening,
                                                          const AuthoringNames& names) const;
    [[nodiscard]] std::string SentenceOf(const RehearsalAct& act) const;
    void Do(const RehearsalAct& act, std::uint64_t tick);
    void RecordWhatWasAsked(std::uint64_t tick);
    // Each answers why it could not be done, or nothing.
    [[nodiscard]] std::string CarryOut(const JsonValue& command, std::uint64_t tick);
    [[nodiscard]] std::string DecideAnswer(const RehearsalAct& act);
    [[nodiscard]] std::string DecideValue(DecisionsByCall<RehearsedAnswer>& answers, const RehearsalAct& act,
                                          const DataFieldSchema& field);
    [[nodiscard]] std::string DecideRefusal(const RehearsalAct& act, const VerbDefinition& verb);
    [[nodiscard]] std::string SettleHold(const RehearsalAct& act, const VerbDefinition& verb);
    [[nodiscard]] std::string ActOnVerb(const RehearsalAct& act);

    RuntimeAssets& Assets;
    LoggingProvider Logging;
    // For why the graph does not run, which only the log is told.
    LogHistory& Logged;
    ConsoleRegistry Console;
    PreviewWorld Preview;
    RehearsalStandIns Cast;
    LogicStepEnvironment Environment;
    RehearsedValues Values;
    // Stood in for. What a person does goes to the preview's own verbs, which do it, but asks these same queries.
    VerbDispatcher GraphVerbs;
    AuthoredQueryDispatcher GraphQueries;
    AuthoredEventDispatcher Events;
    std::unique_ptr<RehearsedVerbs> StoodInVerbs;
    std::unique_ptr<RehearsedQueries> StoodInQueries;
    VerbSequenceRunner Commands;
    LogicGraphSystem* Graphs = nullptr;
    EntityId Self;
    std::shared_ptr<const LogicGraphDesc> Desc;
    std::string WhyNot;
    PlayRecordingWriter Recorder;
    PlayRecordingReader Recorded;
};
