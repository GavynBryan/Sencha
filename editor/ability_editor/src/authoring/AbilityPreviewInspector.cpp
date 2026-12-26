#include "authoring/AbilityPreviewInspector.h"

#include "authoring/AbilityElements.h"
#include "authoring/AbilityPreviewSession.h"
#include "properties/SettingProperties.h"

#include <abilities/AbilityTraceWords.h>

#include <algorithm>
#include <bit>
#include <format>

std::vector<PropertyNode> AbilityPreviewInspector::Nodes() const
{
    const std::deque<AbilityPreviewTickRecord>& history = Preview.History();
    const auto found = std::ranges::find(history, Preview.Tick(), &AbilityPreviewTickRecord::Tick);
    if (found == history.end())
        return {};
    const AbilityPreviewTickRecord& tick = *found;
    const AuthoringNames declared = Declared ? Declared() : AuthoringNames{};
    const JsonValue* data = Data ? Data() : nullptr;
    const AbilityTraceNames names = Preview.TraceNames([&](std::string_view key) {
        return AbilityElementLabel(data, std::string(key), declared);
    });

    std::vector<PropertyNode> nodes;
    nodes.push_back(NoteProperty("tick", "Tick",
                                 std::format("{} \xC2\xB7 time \xC3\x97{:.2f}", tick.Tick, ActorScaleValue(tick.ScaleQ16))));
    for (const auto& [record, leasesHeld] : tick.Activations)
    {
        PropertyNode activation =
            GroupProperty(std::format("activation.{}", record.Sequence),
                          std::format("Activation {}{}", record.Sequence,
                                      record.State == AbilityRecordState::Lingering ? " (ended)" : ""));
        activation.Children.push_back(NoteProperty(std::format("activation.{}.phase", record.Sequence), "Phase",
                                                   AbilityPhaseLabel(names, record.Phase)));
        activation.Children.push_back(NoteProperty(std::format("activation.{}.pulse", record.Sequence), "Pulse",
                                                   std::format("{}", record.Pulse)));
        activation.Children.push_back(NoteProperty(std::format("activation.{}.leases", record.Sequence), "Leases held",
                                                   std::format("{}", leasesHeld)));
        activation.Children.push_back(NoteProperty(std::format("activation.{}.paid", record.Sequence), "Groups paid",
                                                   std::format("{}", std::popcount(record.PaidGroups))));
        activation.Children.push_back(NoteProperty(std::format("activation.{}.cooldown", record.Sequence), "Cooldown",
                                                   record.CooldownStarted ? "started" : "not started"));
        if (record.State == AbilityRecordState::Lingering)
            activation.Children.push_back(NoteProperty(std::format("activation.{}.ended", record.Sequence), "Ended",
                                                       std::string(AbilityEndReasonName(record.EndReason))));
        nodes.push_back(std::move(activation));
    }
    for (std::size_t i = 0; i < tick.Trace.size(); ++i)
        nodes.push_back(NoteProperty(std::format("event.{}", i), std::string(AbilityTraceEventLabel(tick.Trace[i].Event)),
                                     DescribeAbilityTraceRecord(tick.Trace[i], names)));
    return nodes;
}
