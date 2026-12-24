#include "DecisionRecord.h"

#include "DecisionBindings.h"

#include <debug/DebugLines.h>
#include <ecs/World.h>
#include <perception/ObservationMemory.h>
#include <world/transform/TransformComponents.h>

#include <format>
#include <utility>

namespace
{
    const Vec4 kDestinationColor{ 0.2f, 0.9f, 0.4f, 1.0f };
    const Vec4 kTargetColor{ 0.95f, 0.3f, 0.25f, 1.0f };
    const Vec4 kCandidateColor{ 0.35f, 0.6f, 0.95f, 1.0f };
    const Vec4 kRejectedColor{ 0.4f, 0.4f, 0.4f, 1.0f };

    void DrawAgent(DebugLineList& lines, const World& world, EntityId entity, const DecisionAgent& agent)
    {
        const WorldTransform* pose = world.TryGet<WorldTransform>(entity);
        if (pose != nullptr && agent.HasDestination)
        {
            lines.AddOnTop(pose->Value.Position, agent.Destination, kDestinationColor);
            AppendMarker(lines, agent.Destination, 0.4f, kDestinationColor);
        }
        const ObservationMemory* memory = world.TryGet<ObservationMemory>(entity);
        if (const ObservationMemoryEntry* target = memory != nullptr ? FindRemembered(*memory, agent.Target) : nullptr)
        {
            AppendMarker(lines, target->Position, 0.3f, kTargetColor);
            lines.AddOnTop(target->Position, target->Position + target->Velocity * 0.5f, kTargetColor);
        }
    }

    void DrawPlaces(DebugLineList& lines, const CandidateTrace& places)
    {
        for (const CandidateTraceRow& row : places.Rows())
        {
            const bool rejected = row.Outcome == CandidateTraceOutcome::Rejected;
            const Vec3d top = row.Position + Vec3d(0.0f, rejected ? 0.2f : 0.2f + row.Score, 0.0f);
            lines.AddTested(row.Position, top, rejected ? kRejectedColor : kCandidateColor);
        }
    }

    std::string_view EventText(const BoundDecisionExit& exit)
    {
        if (!exit.On)
            return "";
        return *exit.On == DecisionExitEvent::Done ? " on done" : " on nothing possible";
    }

    std::string DescribeOutcome(const DecisionRecord& record, const BoundDecisionExit& exit, DecisionExitOutcome outcome)
    {
        switch (outcome)
        {
        case DecisionExitOutcome::NotReached: return "not reached";
        case DecisionExitOutcome::Taken: return "taken";
        case DecisionExitOutcome::NotNow: return "that has not happened";
        case DecisionExitOutcome::MustStay: return "may not leave yet, and it does not interrupt";
        case DecisionExitOutcome::ConditionFailed:
            return DescribeSelectionOption(record.Trace, *record.Profile->BoundTable(), *exit.Condition);
        case DecisionExitOutcome::NothingToRun: return "nothing there could run";
        }
        return "";
    }

    std::string DescribeStates(const DecisionRecord& record)
    {
        const DecisionStateGraph& graph = record.Profile->States;
        const BoundDecisionState& state = graph.States[record.State];
        if (state.Name.empty())
            return {};
        std::string text = std::format("  in state '{}': {}\n", state.Name, record.Entered);
        const BoundDecisionState& weighed = graph.States[record.WeighedIn];
        for (std::size_t index = 0; index < record.Exits.size(); ++index)
        {
            const BoundDecisionExit& exit = weighed.Exits[index];
            text += std::format("  exit from {} to {}{}: {}\n", weighed.Name, graph.States[exit.To].Name, EventText(exit),
                                DescribeOutcome(record, exit, record.Exits[index]));
        }
        return text;
    }

    // The profile may have been bound again since, or not bind any more: then what was recorded is of another table.
    std::string DescribeChoice(const DecisionRecord& record)
    {
        const SelectionTable* table = record.Profile != nullptr ? record.Profile->BoundTable() : nullptr;
        if (table == nullptr)
            return "what it decides with does not bind\n";
        std::string text = std::format("{}: {}\n", DecisionProfileText(record.Profile->Profile), record.Note);
        if (record.Revision != record.Profile->Revision)
            return text + "  what it decides with has changed since\n";
        return text + DescribeStates(record)
            + DescribeSelectionTrace(record.Trace, *table, record.Profile->States.States[record.State].Tactics);
    }
}

std::string DescribeExitTaken(const DecisionRecord& record, std::uint32_t exit)
{
    const BoundDecisionState& from = record.Profile->States.States[record.WeighedIn];
    const BoundDecisionExit& taken = from.Exits[exit];
    std::string text = std::format("from '{}'{}", from.Name, EventText(taken));
    if (taken.Condition)
        text += ": " + DescribeRequirements(record.Trace, *record.Profile->BoundTable(), *taken.Condition);
    return text;
}

std::string DescribeDecision(const DecisionRecord& record)
{
    std::string text = DescribeChoice(record);
    if (!record.Refused.empty())
        text += std::format("  last refusal: {}\n", record.Refused);
    if (record.Places)
        text += DescribeCandidateTrace(*record.Places);
    if (record.LastFailedPlaces)
        text += "  last run that found nowhere:\n" + DescribeCandidateTrace(*record.LastFailedPlaces);
    return text;
}

void DrawDecisions(World& world, const DecisionRunSettings& settings, std::span<const DecisionRecord> records)
{
    if (!world.HasResource<DebugLineChannels>())
        world.AddResource<DebugLineChannels>();
    DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
    DebugLineList& lines = channels.Lines(channels.Channel(settings.DebugChannel));
    lines.Clear();
    if (!settings.Drawing)
        return;
    std::as_const(world).ForEachComponent<DecisionAgent>(
        [&](EntityId entity, const DecisionAgent& agent) { DrawAgent(lines, world, entity, agent); });
    for (const DecisionRecord& record : records)
        if (record.Places)
            DrawPlaces(lines, *record.Places);
}
