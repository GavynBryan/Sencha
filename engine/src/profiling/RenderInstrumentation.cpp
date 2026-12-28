#include <profiling/RenderInstrumentation.h>

#include <array>
#include <cstddef>

const char* ToString(RenderProfileMode mode)
{
    switch (mode)
    {
    case RenderProfileMode::Off:      return "off";
    case RenderProfileMode::Counters: return "counters";
    case RenderProfileMode::Gpu:      return "gpu";
    case RenderProfileMode::Capture:  return "capture";
    }
    return "off";
}

namespace
{
// In GpuScope's order.
constexpr std::array kGpuScopeNames{
    "Phase/Offscreen",
    "Phase/MainColor",
    "Phase/Mirrored",
    "Phase/Blended",
    "Phase/Post",
    "Phase/Output",
    "Phase/ApplicationUi",
    "Phase/DevelopmentOverlay",
    "Phase/Screen",
    "Shadow/Views",
    "Skin/Pose",
    "Forward/Opaque",
    "Ui/Textures",
    "Particles",
    "ParticleMeshes",
    "LinkedViews",
    "FluidRipples",
    "SceneCopy",
    "Reflections",
    "Forward/Polished",
};
static_assert(kGpuScopeNames.size() == static_cast<std::size_t>(GpuScope::Count));
}

const char* ToString(GpuScope scope)
{
    const auto index = static_cast<std::size_t>(scope);
    return index < kGpuScopeNames.size() ? kGpuScopeNames[index] : "?";
}

bool ParseRenderProfileMode(std::string_view name, RenderProfileMode& mode)
{
    if (name == "off")
    {
        mode = RenderProfileMode::Off;
        return true;
    }
    if (name == "counters")
    {
        mode = RenderProfileMode::Counters;
        return true;
    }
    if (name == "gpu")
    {
        mode = RenderProfileMode::Gpu;
        return true;
    }
    if (name == "capture")
    {
        mode = RenderProfileMode::Capture;
        return true;
    }
    return false;
}

RenderInstrumentation ResolveInstrumentationBundle(RenderProfileMode active,
                                                   RenderStats* stats,
                                                   RenderStatsHistory* statsHistory,
                                                   CpuScopeTimings* cpuScopes,
                                                   GpuTimestampPool* gpuTimestamps,
                                                   RenderCapture* capture)
{
    const bool counters = active >= RenderProfileMode::Counters;
    RenderInstrumentation bundle;
    bundle.Stats = counters ? stats : nullptr;
    bundle.StatsHistory = counters ? statsHistory : nullptr;
    bundle.CpuScopes = counters ? cpuScopes : nullptr;
    bundle.GpuTimestamps =
        active >= RenderProfileMode::Gpu ? gpuTimestamps : nullptr;
    bundle.Capture = active >= RenderProfileMode::Capture ? capture : nullptr;
    return bundle;
}
