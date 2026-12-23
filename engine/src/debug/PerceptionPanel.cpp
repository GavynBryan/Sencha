#include <debug/PerceptionPanel.h>

#include <ecs/World.h>
#include <perception/ObservationMemory.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionSystem.h>

#include <imgui.h>

#include <cstdio>

namespace
{
    const char* OutcomeName(SightOutcome outcome)
    {
        switch (outcome)
        {
        case SightOutcome::Seen: return "seen";
        case SightOutcome::OutOfRange: return "out of range";
        case SightOutcome::OutsideCone: return "outside cone";
        case SightOutcome::Blocked: return "blocked";
        case SightOutcome::Untested: return "untested (ray cap)";
        }
        return "?";
    }

    const char* CoverageName(ScanCoverage coverage)
    {
        switch (coverage)
        {
        case ScanCoverage::NotEvaluated: return "not evaluated";
        case ScanCoverage::Partial: return "partial";
        case ScanCoverage::Complete: return "complete";
        }
        return "?";
    }
}

PerceptionPanel::PerceptionPanel(const World& world, PerceptionSystem& perception)
    : Entities(world)
    , Perception(perception)
{
}

DebugWindowDesc PerceptionPanel::Describe() const
{
    return { .Id = "perception", .Title = "Perception", .DefaultSize = Vec2d(600.0f, 420.0f) };
}

void PerceptionPanel::DrawContents()
{
    const SightStats& stats = Perception.LastSightStats();
    ImGui::Text("sensors %u (unusable %u)  targets %u  candidates %u", stats.Sensors, stats.UnusableSensors,
                stats.Targets, stats.Candidates);
    ImGui::Text("seen %u  blocked %u  out of range %u  outside cone %u  untested %u", stats.Seen,
                stats.Blocked, stats.OutOfRange, stats.OutsideCone, stats.Untested);
    ImGui::Text("rays %u  partial scans %u", stats.Raycasts, stats.PartialScans);
    const HearingStats& hearing = Perception.LastHearingStats();
    ImGui::Text("ears %u  stimuli %u  heard %u", hearing.Sensors, hearing.Stimuli, hearing.Heard);
    ImGui::Text("walks %u of %u  questions %u of %u  unasked %u  partial scans %u", hearing.Walks,
                HearingStats::kMostWalks, hearing.Questions, HearingStats::kMostQuestions, hearing.Unasked,
                hearing.PartialScans);

    const PerceptionFrame* frame = Entities.TryGetResource<PerceptionFrame>();
    const EntityId selected = Perception.SelectedObserver();
    ImGui::SeparatorText("Observers");
    for (const EntityId observer : Perception.LastObservers())
    {
        const ScanCoverage coverage =
            frame != nullptr ? frame->CoverageOf(observer) : ScanCoverage::NotEvaluated;
        char label[96];
        std::snprintf(label, sizeof(label), "entity %u:%u  %s", observer.Index, observer.Generation,
                      CoverageName(coverage));
        if (ImGui::Selectable(label, observer == selected))
            Perception.SelectObserver(observer == selected ? EntityId{} : observer);
    }

    if (!selected.IsValid())
    {
        ImGui::TextDisabled("select an observer to see each candidate");
        return;
    }
    ImGui::SeparatorText("Candidates");
    if (ImGui::BeginTable("candidates", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
    {
        ImGui::TableSetupColumn("target");
        ImGui::TableSetupColumn("outcome");
        ImGui::TableSetupColumn("distance");
        ImGui::TableHeadersRow();
        for (const SightTraceRow& row : Perception.LastTrace())
        {
            if (row.Observer != selected)
                continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u:%u", row.Target.Index, row.Target.Generation);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(OutcomeName(row.Outcome));
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", (row.Sample - row.Eye).Magnitude());
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Memory");
    const ObservationMemory* memory = Entities.TryGet<ObservationMemory>(selected);
    if (memory == nullptr)
    {
        ImGui::TextDisabled("this observer has no memory");
        return;
    }
    if (ImGui::BeginTable("memory", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
    {
        ImGui::TableSetupColumn("subject");
        ImGui::TableSetupColumn("position");
        ImGui::TableSetupColumn("speed");
        ImGui::TableSetupColumn("age / tracked");
        ImGui::TableHeadersRow();
        for (std::uint32_t index = 0; index < memory->Count; ++index)
        {
            const ObservationMemoryEntry& entry = memory->Entries[index];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (entry.Subject.IsValid())
                ImGui::Text("%u:%u", entry.Subject.Index, entry.Subject.Generation);
            else
                ImGui::TextUnformatted("anonymous");
            ImGui::TableNextColumn();
            ImGui::Text("%.1f %.1f %.1f", entry.Position.X, entry.Position.Y, entry.Position.Z);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", entry.Velocity.Magnitude());
            ImGui::TableNextColumn();
            ImGui::Text("%.2f / %.2f", entry.Age, entry.Tracked);
        }
        ImGui::EndTable();
    }
}
