#include <logic/graph/LogicGraphRecording.h>

#include "LogicGraphPaths.h"

#include <logic/graph/LogicKeyPath.h>
#include <recording/PlayRecordingWriter.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::array kDidNames = std::to_array<std::pair<LogicGraphDid, std::string_view>>({
    { LogicGraphDid::Started, "started" },
    { LogicGraphDid::CameBack, "came_back" },
    { LogicGraphDid::Stopped, "stopped" },
    { LogicGraphDid::EnteredState, "entered_state" },
    { LogicGraphDid::BeganFlow, "began_flow" },
    { LogicGraphDid::RanStep, "ran_step" },
    { LogicGraphDid::ConditionSettled, "condition_settled" },
    { LogicGraphDid::TurnedEventAway, "turned_event_away" },
    { LogicGraphDid::BeganToWait, "began_to_wait" },
    { LogicGraphDid::WentOn, "went_on" },
    { LogicGraphDid::StartedBranch, "started_branch" },
    { LogicGraphDid::FlowStopped, "flow_stopped" },
    { LogicGraphDid::FoundItRunning, "found_it_running" },
    { LogicGraphDid::HoldTaken, "hold_taken" },
    { LogicGraphDid::HoldWaits, "hold_waits" },
    { LogicGraphDid::HoldCompleted, "hold_completed" },
    { LogicGraphDid::HoldFailed, "hold_failed" },
    { LogicGraphDid::HoldPassedOn, "hold_passed_on" },
    { LogicGraphDid::HoldReleased, "hold_released" },
    { LogicGraphDid::LeftState, "left_state" },
    { LogicGraphDid::SlotEmpty, "slot_empty" },
    { LogicGraphDid::SlotOverfull, "slot_overfull" },
    { LogicGraphDid::Ended, "ended" },
    { LogicGraphDid::PutOff, "put_off" },
});

// A key of the table is the whole way to it, "fight/wave/spawning"; what it is called where it is written comes last.
std::string_view WrittenKey(std::string_view key)
{
    return key.substr(key.rfind('/') + 1);
}

const CompiledLogicState& StateOfStep(const CompiledLogicGraphPart& part, std::uint16_t step)
{
    return *std::ranges::find_if(part.States, [&](const CompiledLogicState& state) {
        return step >= state.FirstStep && step < state.EndStep;
    });
}

std::string PathOfStep(const CompiledLogicGraph& graph, std::uint16_t part, std::uint16_t step)
{
    const CompiledLogicState& state = StateOfStep(graph.Parts[part], step);
    return LogicKeyPath(WrittenKey(state.Key), step >= state.FirstHold ? "holds" : "steps",
                        WrittenKey(graph.Table.Steps[step].Key));
}

// Whether it says which of the step's exits it is about.
bool IsAboutAnExit(const LogicGraphRecord& record)
{
    switch (record.Did)
    {
    case LogicGraphDid::RanStep: return !LogicStepStopped(record);
    case LogicGraphDid::ConditionSettled: return record.Exit != 0;
    case LogicGraphDid::WentOn:
    case LogicGraphDid::StartedBranch: return true;
    default: return false;
    }
}

std::string PathOf(const LogicGraphRecord& record)
{
    const CompiledLogicGraph& graph = *record.Graph;
    if (record.Did == LogicGraphDid::SlotEmpty || record.Did == LogicGraphDid::SlotOverfull)
        return LogicKeyPath({}, "slots", graph.Parts[record.Part].Slots[record.Exit].Key);
    if (record.Step != kNoLogicStep)
    {
        const std::string step = PathOfStep(graph, record.Part, record.Step);
        const std::vector<std::string>& exits = graph.Table.Steps[record.Step].ExitNames;
        return IsAboutAnExit(record) && record.Exit < exits.size() ? std::format("{}#{}", step, exits[record.Exit])
                                                                   : step;
    }
    if (record.State == kNoLogicState)
        return {};
    const CompiledLogicState& state = graph.Parts[record.Part].States[record.State];
    const bool byExit = record.Did == LogicGraphDid::LeftState || record.Did == LogicGraphDid::TurnedEventAway;
    return byExit ? LogicKeyPath(WrittenKey(state.Key), "exits", state.Exits[record.Exit].Key)
                  : LogicKeyPath({}, "states", WrittenKey(state.Key));
}

JsonValue PlacesValue(const std::vector<std::uint16_t>& places)
{
    JsonValue::Array values;
    for (const std::uint16_t place : places)
        values.emplace_back(static_cast<double>(place));
    return JsonValue(std::move(values));
}

JsonValue::Object MoreOf(const LogicGraphRecord& record)
{
    const CompiledLogicSteps& table = record.Graph->Table;
    JsonValue::Object more;
    if (record.Already)
        more.emplace_back(LogicGraphRecordMember::kAlready, JsonValue(true));
    if (record.Failed)
        more.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
    const std::uint16_t frame =
        record.Step != kNoLogicStep ? table.Steps[record.Step].Frame : record.Graph->Parts[record.Part].Frame;
    if (const std::vector<std::uint16_t> places = LogicListPlaces(table, frame, record.Instance); !places.empty())
        more.emplace_back(LogicGraphRecordMember::kEach, PlacesValue(places));
    return more;
}

class HistoryLanes
{
public:
    HistoryLanes(const World& world, PlayRecordingWriter& out)
        : Entities(world)
        , Out(out)
    {
    }

    // The lane of `part`, for the instance of it that `instance` of `frame` is in.
    std::uint32_t Of(const LogicGraphRecord& record, std::uint16_t part, std::uint16_t frame, std::uint16_t instance)
    {
        const CompiledLogicGraph& graph = *record.Graph;
        const CompiledLogicGraphPart& run = graph.Parts[part];
        const std::uint16_t of = graph.Table.InstanceOf(run.Frame, frame, instance);
        const bool isRun = run.RunBy != kNoLogicStep;
        const std::string_view by = isRun ? std::string_view(graph.Table.Steps[run.RunBy].Key) : std::string_view();
        return Out.Lane(
            std::format("{} {}:{} {} {} {}", kLogicGraphLane, record.Self.Index, record.Self.Generation, run.Asset, by, of),
            [&] {
                PlayLane lane{ .Kind = std::string(kLogicGraphLane), .Entity = EntityNameForLog(Entities, record.Self),
                               .Asset = run.Asset };
                if (!isRun)
                    return lane;
                lane.Label = by;
                for (const std::uint16_t place : LogicListPlaces(graph.Table, run.Frame, of))
                    lane.Label += std::format(" #{}", place + 1);
                lane.Within = Of(record, run.Within, run.Frame, of);
                lane.WithinAt = PathOfStep(graph, run.Within, run.RunBy);
                return lane;
            });
    }

private:
    const World& Entities;
    PlayRecordingWriter& Out;
};
} // namespace

std::string_view LogicGraphDidName(LogicGraphDid did)
{
    const auto found = std::ranges::find(kDidNames, did, &std::pair<LogicGraphDid, std::string_view>::first);
    return found != kDidNames.end() ? found->second : std::string_view();
}

std::optional<LogicGraphDid> LogicGraphDidNamed(std::string_view name)
{
    const auto found = std::ranges::find(kDidNames, name, &std::pair<LogicGraphDid, std::string_view>::second);
    return found != kDidNames.end() ? std::optional(found->first) : std::nullopt;
}

void WriteLogicGraphHistory(const LogicGraphHistory& history, const World& world, const VerbRegistry& verbs,
                            PlayRecordingWriter& out)
{
    HistoryLanes lanes(world, out);
    const auto write = [&](const LogicGraphRecord& record) {
        if (record.Graph == nullptr)
            return;
        const std::uint16_t frame = record.Step != kNoLogicStep ? record.Graph->Table.Steps[record.Step].Frame
                                                                : record.Graph->Parts[record.Part].Frame;
        out.Add({ .Tick = record.Tick,
                  .Lane = lanes.Of(record, record.Part, frame, record.Instance),
                  .Did = std::string(LogicGraphDidName(record.Did)),
                  .At = PathOf(record),
                  .Says = DescribeLogicGraphRecord(record, verbs),
                  .More = MoreOf(record) });
    };
    out.AddLost(kLogicGraphLane, history.ForEachSince(out.SeenOf(std::string(kLogicGraphLane)), write));
}
