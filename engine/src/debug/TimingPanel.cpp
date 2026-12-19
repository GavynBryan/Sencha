#include <debug/TimingPanel.h>

#include "NamedValueTable.h"

#include <debug/DebugOverlayColors.h>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
    float Ms(double seconds)
    {
        return static_cast<float>(seconds * 1000.0);
    }

    struct WindowStats
    {
        double Avg = 0.0;
        double Min = 0.0;
        double Max = 0.0;
        double StdDev = 0.0;
    };

    // Of the raw dt of the newest samples that make up `seconds`.
    WindowStats RawStats(const TimingHistory& history, double seconds)
    {
        WindowStats stats{};
        double sum = 0.0;
        double sumSq = 0.0;
        std::size_t count = 0;
        for (std::size_t i = history.Size(); i > 0; --i)
        {
            const auto& sample = history.GetChronological(i - 1);
            if (count == 0)
            {
                stats.Min = sample.RawDtSeconds;
                stats.Max = sample.RawDtSeconds;
            }
            stats.Min = std::min(stats.Min, sample.RawDtSeconds);
            stats.Max = std::max(stats.Max, sample.RawDtSeconds);
            sum += sample.RawDtSeconds;
            sumSq += sample.RawDtSeconds * sample.RawDtSeconds;
            ++count;
            if (sum >= seconds)
                break;
        }

        stats.Avg = count > 0 ? sum / static_cast<double>(count) : 0.0;
        const double variance = count > 0
            ? std::max(0.0, sumSq / static_cast<double>(count) - stats.Avg * stats.Avg)
            : 0.0;
        stats.StdDev = std::sqrt(variance);
        return stats;
    }

    const char* LifecycleName(int state)
    {
        switch (state)
        {
        case 0: return "Running";
        case 1: return "Resizing";
        case 2: return "SwapchainInvalid";
        case 3: return "RebuildingSwapchain";
        case 4: return "RecoveringPresentation";
        case 5: return "Minimized";
        case 6: return "Suspended";
        default: return "Unknown";
        }
    }

    const char* DiscontinuityName(int reason)
    {
        switch (reason)
        {
        case 0: return "None";
        case 1: return "Resize";
        case 2: return "SwapchainInvalidated";
        case 3: return "SwapchainRecreated";
        case 4: return "Minimized";
        case 5: return "Restored";
        case 6: return "Suspended";
        case 7: return "SimulationPause";
        case 8: return "Teleport";
        case 9: return "ZoneLoad";
        case 10: return "RegistryReset";
        default: return "Unknown";
        }
    }

    const char* YesOrNo(bool value)
    {
        return value ? "yes" : "no";
    }

    void DrawFrameIntervals(const TimingHistory& history)
    {
        ImGui::SeparatorText("Frame interval (ms)");
        if (!BeginNamedValueTable("intervals", 4))
            return;
        const WindowStats oneSecond = RawStats(history, 1.0);
        DrawNamedValue("1 s avg", "%.3f", Ms(oneSecond.Avg));
        DrawNamedValue("min", "%.3f", Ms(oneSecond.Min));
        DrawNamedValue("max", "%.3f", Ms(oneSecond.Max));
        DrawNamedValue("std", "%.3f", Ms(oneSecond.StdDev));
        const WindowStats fiveSeconds = RawStats(history, 5.0);
        DrawNamedValue("5 s avg", "%.3f", Ms(fiveSeconds.Avg));
        DrawNamedValue("min", "%.3f", Ms(fiveSeconds.Min));
        DrawNamedValue("max", "%.3f", Ms(fiveSeconds.Max));
        DrawNamedValue("std", "%.3f", Ms(fiveSeconds.StdDev));
        EndNamedValueTable();
    }

    // Negative while there is no estimate.
    void DrawEstimate(const char* name, double seconds)
    {
        if (seconds < 0.0)
            DrawNamedValue(name, "%s", "none");
        else
            DrawNamedValue(name, "%.2f", Ms(seconds));
    }

    void DrawFrameTimes(const TimingFrameSample& latest)
    {
        ImGui::SeparatorText("This frame (ms)");
        if (!BeginNamedValueTable("frame", 3))
            return;
        // Raw is the measurement. Locked is raw without the scheduler's noise, and is what
        // advances the simulation, in steps of tick dt.
        DrawNamedValue("raw dt", "%.3f", Ms(latest.RawDtSeconds));
        DrawNamedValue("locked dt", "%.3f", Ms(latest.LockedDtSeconds));
        DrawNamedValue("raw - locked", "%+.3f", Ms(latest.RawDtSeconds - latest.LockedDtSeconds));
        DrawNamedValue("tick dt", "%.3f", Ms(latest.TickDtSeconds));
        DrawNamedValue("presentation dt", "%.3f", Ms(latest.PresentationDtSeconds));
        DrawNamedValue("render record", "%.3f", Ms(latest.RenderRecordSeconds));
        DrawNamedValue("frame slot wait", "%.3f", Ms(latest.FrameSlotWaitSeconds));
        DrawNamedValue("acquire wait", "%.3f", Ms(latest.AcquireWaitSeconds));
        DrawNamedValue("submit", "%.3f", Ms(latest.SubmitSeconds));
        DrawNamedValue("present", "%.3f", Ms(latest.PresentSeconds));
        DrawEstimate("present latency", latest.PresentLatencyEstimateSeconds);
        DrawEstimate("frame latency", latest.FrameLatencyEstimateSeconds);
        EndNamedValueTable();
    }

    void DrawSimulation(const TimingFrameSample& latest)
    {
        ImGui::SeparatorText("Simulation");
        if (!BeginNamedValueTable("simulation", 3))
            return;
        const double fps = latest.RawDtSeconds > 0.0 ? 1.0 / latest.RawDtSeconds : 0.0;
        DrawNamedValue("fps", "%.1f", fps);
        DrawNamedValue("fixed ticks", "%u", latest.FixedTicks);
        DrawNamedValue("alpha", "%.3f", latest.InterpolationAlpha);
        DrawNamedValue("relocations", "%u", latest.World.Relocations);
        DrawNamedValue("most in a frame", "%u", latest.World.RelocationsHighWater);
        EndNamedValueTable();
    }

    void DrawPresentation(const TimingFrameSample& latest)
    {
        ImGui::SeparatorText("Presentation");
        if (BeginNamedValueTable("presentation", 3))
        {
            DrawNamedValue("present mode", "%d", latest.PresentMode);
            DrawNamedValue("images", "%u", latest.SwapchainImageCount);
            DrawNamedValue("image", "%u", latest.SwapchainImageIndex);
            DrawNamedValue("generation", "%llu", static_cast<unsigned long long>(latest.SwapchainGeneration));
            DrawNamedValue("recreates", "%llu", static_cast<unsigned long long>(latest.SwapchainRecreateCount));
            DrawNamedValue("render result", "%d", latest.RenderResult);
            DrawNamedValue("presents waiting", "<= %d", latest.PresentsOutstandingMax);
            DrawNamedValue("late waits", "%u", latest.PresentWaitLate);
            DrawNamedValue("presented", "%s", YesOrNo(latest.Presented));
            DrawNamedValue("lifecycle only", "%s", YesOrNo(latest.LifecycleOnly));
            EndNamedValueTable();
        }
        ImGui::TextColored(DebugColors::Dim, "lifecycle");
        ImGui::SameLine();
        ImGui::TextUnformatted(LifecycleName(latest.LifecycleState));
        ImGui::SameLine();
        ImGui::TextColored(DebugColors::Dim, " discontinuity");
        ImGui::SameLine();
        ImGui::TextUnformatted(DiscontinuityName(latest.TemporalDiscontinuityReason));

        if (latest.SwapchainRecreated)
            ImGui::TextColored(DebugColors::Good, "Swapchain recreated this frame");
        if (latest.PresentationReset)
            ImGui::TextColored(DebugColors::Warning, "Presentation reset this frame");
    }

    constexpr float kFrameGraphTopMs = 40.0f;
    constexpr float kWaitGraphTopMs = 20.0f;
    constexpr float kTickGraphTop = 5.0f;
    // For what is between 0 and 1, or did or did not happen.
    constexpr float kUnitGraphTop = 1.0f;

    // Heights, in lines of text.
    constexpr float kTallGraph = 5.0f;
    constexpr float kMediumGraph = 4.0f;
    constexpr float kShortGraph = 2.0f;

    void DrawLineGraph(const char* name, const std::array<float, 512>& values, int count, float highest, float lines)
    {
        ImGui::PlotLines(name, values.data(), count, 0, nullptr, 0.0f, highest,
                         ImVec2(0.0f, lines * ImGui::GetTextLineHeight()));
    }

    void DrawBarGraph(const char* name, const std::array<float, 512>& values, int count, float highest, float lines)
    {
        ImGui::PlotHistogram(name, values.data(), count, 0, nullptr, 0.0f, highest,
                             ImVec2(0.0f, lines * ImGui::GetTextLineHeight()));
    }
}

TimingPanel::TimingPanel(TimingHistory& history)
    : History(history)
{
}

DebugWindowDesc TimingPanel::Describe() const
{
    return { .Id = "timing", .Title = "Timing", .DefaultSize = Vec2d(640.0f, 560.0f) };
}

void TimingPanel::DrawContents()
{
    const TimingFrameSample* latest = History.Latest();
    if (latest == nullptr)
    {
        ImGui::TextUnformatted("Waiting for timing samples.");
        return;
    }
    FillSeries();

    DrawFrameIntervals(History);
    DrawFrameTimes(*latest);
    DrawSimulation(*latest);
    DrawPresentation(*latest);
    DrawGraphs();
}

void TimingPanel::DrawGraphs() const
{
    ImGui::SeparatorText("History");
    const int count = static_cast<int>(std::min<std::size_t>(History.Size(), RawDt.size()));
    DrawLineGraph("Raw DT", RawDt, count, kFrameGraphTopMs, kTallGraph);
    DrawLineGraph("Tick DT", TickDt, count, kFrameGraphTopMs, kTallGraph);
    DrawLineGraph("Presentation DT", PresentationDt, count, kFrameGraphTopMs, kTallGraph);
    DrawLineGraph("Alpha", Alpha, count, kUnitGraphTop, kTallGraph);
    DrawBarGraph("Fixed Ticks", FixedTicks, count, kTickGraphTop, kTallGraph);
    DrawBarGraph("Swapchain Events", SwapchainEvents, count, kUnitGraphTop, kShortGraph);
    DrawBarGraph("Presentation Resets", PresentationResetEvents, count, kUnitGraphTop, kShortGraph);
    DrawBarGraph("Lifecycle-only Frames", LifecycleEvents, count, kUnitGraphTop, kShortGraph);
    DrawLineGraph("Acquire", Acquire, count, kWaitGraphTopMs, kMediumGraph);
    DrawLineGraph("Present", Present, count, kWaitGraphTopMs, kMediumGraph);
}

void TimingPanel::FillSeries()
{
    RawDt.fill(0.0f);
    TickDt.fill(0.0f);
    PresentationDt.fill(0.0f);
    Alpha.fill(0.0f);
    FixedTicks.fill(0.0f);
    Acquire.fill(0.0f);
    Present.fill(0.0f);
    SwapchainEvents.fill(0.0f);
    PresentationResetEvents.fill(0.0f);
    LifecycleEvents.fill(0.0f);

    const std::size_t count = std::min<std::size_t>(History.Size(), RawDt.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& sample = History.GetChronological(History.Size() - count + i);
        RawDt[i] = Ms(sample.RawDtSeconds);
        TickDt[i] = Ms(sample.TickDtSeconds);
        PresentationDt[i] = Ms(sample.PresentationDtSeconds);
        Alpha[i] = static_cast<float>(sample.InterpolationAlpha);
        FixedTicks[i] = static_cast<float>(sample.FixedTicks);
        Acquire[i] = Ms(sample.AcquireWaitSeconds);
        Present[i] = Ms(sample.PresentSeconds);
        SwapchainEvents[i] = sample.SwapchainRecreated ? 1.0f : 0.0f;
        PresentationResetEvents[i] = sample.PresentationReset ? 1.0f : 0.0f;
        LifecycleEvents[i] = sample.LifecycleOnly ? 1.0f : 0.0f;
    }
}
