#include <profiling/CpuScopeTimings.h>

#include <algorithm>
#include <iterator>

namespace
{
struct CpuScopeName
{
    CpuScope Scope;
    const char* Name;
};

constexpr CpuScopeName kNames[] = {
    { CpuScope::Extraction, "Extract/Meshes" },
    { CpuScope::LightSelection, "Extract/Lights" },
    { CpuScope::ShadowGather, "Extract/ShadowCasters" },
    { CpuScope::ShadowResidency, "Extract/ShadowResidency" },
    { CpuScope::ShadowRecord, "Record/ShadowViews" },
    { CpuScope::ForwardRecord, "Record/ForwardOpaque" },
    { CpuScope::UiUpdate, "Ui/Update" },
    { CpuScope::UiExtract, "Ui/Extract" },
    { CpuScope::ParticleSimulate, "Particles/Simulate" },
    { CpuScope::ParticleExtract, "Particles/Extract" },
    { CpuScope::ParticleCollide, "Particles/Collide" },
    { CpuScope::LinkedViewExtraction, "Extract/LinkedViews" },
    { CpuScope::ReflectionExtraction, "Extract/Reflections" },
    { CpuScope::DecalMarks, "Extract/DecalMarks" },
};
static_assert(std::size(kNames) == kCpuScopeCount);
}

const char* ToString(CpuScope scope)
{
    const auto* const entry = std::ranges::find(kNames, scope, &CpuScopeName::Scope);
    return entry != std::end(kNames) ? entry->Name : "?";
}
