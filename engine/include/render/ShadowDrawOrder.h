#pragma once

#include <render/ShadowCasterSet.h>

// Casters draw together when they share the shadow pipeline, the mesh buffers, and the
// section's draw parameters: everything vkCmdDrawIndexed takes except the instance range.
// A clipped caster uses another pipeline, so it never joins an unclipped draw.
[[nodiscard]] inline bool SameShadowDraw(const ShadowCasterItem& a, const ShadowCasterItem& b)
{
    return a.DoubleSided == b.DoubleSided
        && a.ClipPlane.has_value() == b.ClipPlane.has_value()
        && a.Mesh == b.Mesh
        && a.SectionIndex == b.SectionIndex;
}

// Sort order matching SameShadowDraw, so equal draws land adjacent.
[[nodiscard]] inline bool ShadowDrawOrderLess(const ShadowCasterItem& a, const ShadowCasterItem& b)
{
    if (a.DoubleSided != b.DoubleSided)
        return static_cast<int>(a.DoubleSided) < static_cast<int>(b.DoubleSided);
    if (a.ClipPlane.has_value() != b.ClipPlane.has_value())
        return !a.ClipPlane.has_value();
    if (a.Mesh.Index != b.Mesh.Index)
        return a.Mesh.Index < b.Mesh.Index;
    if (a.Mesh.Generation != b.Mesh.Generation)
        return a.Mesh.Generation < b.Mesh.Generation;
    return a.SectionIndex < b.SectionIndex;
}
