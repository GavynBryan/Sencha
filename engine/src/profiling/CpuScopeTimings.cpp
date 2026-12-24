#include <profiling/CpuScopeTimings.h>

const char* ToString(CpuScope scope)
{
    switch (scope)
    {
    case CpuScope::Extraction:     return "Extract/Meshes";
    case CpuScope::LightSelection: return "Extract/Lights";
    case CpuScope::ShadowGather:   return "Extract/ShadowCasters";
    case CpuScope::ShadowResidency: return "Extract/ShadowResidency";
    case CpuScope::ShadowRecord:   return "Record/ShadowViews";
    case CpuScope::ForwardRecord:  return "Record/ForwardOpaque";
    case CpuScope::UiUpdate:       return "Ui/Update";
    case CpuScope::UiExtract:      return "Ui/Extract";
    case CpuScope::ParticleSimulate: return "Particles/Simulate";
    case CpuScope::ParticleExtract: return "Particles/Extract";
    case CpuScope::ParticleCollide: return "Particles/Collide";
    case CpuScope::LinkedViewExtraction: return "Extract/LinkedViews";
    case CpuScope::ReflectionExtraction: return "Extract/Reflections";
    case CpuScope::DecalMarks:     return "Extract/DecalMarks";
    case CpuScope::Count:          break;
    }
    return "?";
}
