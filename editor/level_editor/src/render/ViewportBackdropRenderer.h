#pragma once

#include <graphics/vulkan/BufferlessPass.h>
#include <render/OutputTransformParams.h>

struct EditorViewport;

// Fills each editor viewport rect with a near-black vertical gradient, drawn first
// in the scene so it replaces the engine's (shared) clear color inside the viewport
// only — giving the dark "analog scope" look of the editor mockup without touching
// the game's clear. Perspective viewports get a faint top->horizon lift; ortho are
// flat. Its colours are tuned on screen, so it draws the scene values `output`
// turns into them, and a translucent surface still blends over it.
class ViewportBackdropRenderer
{
public:
    void Setup(const RendererServices& services);
    void DrawViewport(const FrameContext& frame, const EditorViewport& viewport, const OutputTransformParams& output);
    void Teardown() { Pass.Teardown(); }

private:
    BufferlessPass Pass;
};
