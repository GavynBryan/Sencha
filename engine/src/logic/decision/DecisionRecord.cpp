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
}

std::string DescribeDecision(const DecisionRecord& record)
{
    const SelectionTable* table = record.Profile != nullptr ? record.Profile->BoundTable() : nullptr;
    std::string text = table != nullptr ? std::format("{}: {}\n", DecisionProfileText(record.Profile->Profile), record.Note)
                                        : "what it decides with does not bind\n";
    if (table != nullptr)
        text += DescribeSelectionTrace(record.Trace, *table);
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
