#pragma once

#include <graphics/vulkan/BufferlessPass.h>

struct EditorViewport;
struct GridSettings;

// Live look knobs, driven by editor.grid.* cvars (read once per frame by the render
// feature). Defaults match the prior hardcoded constants.
struct GridStyle
{
    float CellPx     = 14.0f; // target on-screen cell size (density)
    float Opacity    = 0.6f;  // line opacity
    float Brightness = 0.62f; // line color (gray level)
    float FadeStart  = 0.2f;  // horizon fade start, as a fraction of the reach
};

struct CameraRenderData;

class GpuGridRenderer
{
public:
    void Setup(const RendererServices& services);
    void DrawViewport(const FrameContext& frame,
                      const EditorViewport& viewport,
                      const CameraRenderData& camera,
                      const GridSettings& gridSettings,
                      const GridStyle& style);
    void Teardown() { Pass.Teardown(); }

private:
    BufferlessPass Pass;
};
