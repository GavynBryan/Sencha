#pragma once

#include <graphics/vulkan/BufferlessPass.h>
#include <math/Vec.h>

// Live look knobs, driven by editor.preview.backdrop.* cvars (read once per
// frame by the composition root and pushed onto the render feature).
struct PreviewBackdropStyle
{
    // Linear RGB (the cvar's #1e8fff sRGB default); w = intensity.
    Vec4 LineColor{ 0.013f, 0.274f, 1.0f, 1.6f };
    float CellPx = 64.0f; // grid cell size in pixels
    float GlowPx = 1.0f;  // halo sigma in pixels
};

// Fills the material preview target with black plus a screen-space grid of
// glowing lines, drawn before the mesh so it replaces the clear color. Depth
// is untouched; the previewed mesh renders over it.
class PreviewBackdropRenderer
{
public:
    void Setup(const RendererServices& services);
    void Draw(const FrameContext& frame, const PreviewBackdropStyle& style);
    void Teardown() { Pass.Teardown(); }

private:
    BufferlessPass Pass;
};
