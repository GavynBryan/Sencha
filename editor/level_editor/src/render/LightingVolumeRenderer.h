#pragma once

#include <graphics/vulkan/ColoredVertexPipelines.h>
#include "render/EditorWideLinePipeline.h"

#include "viewport/EditorViewport.h"

#include <graphics/vulkan/Renderer.h>

class EditorScene;
class SelectionService;

// The boxes of the scene's irradiance and reflection volumes. A selected one also shows where its probes will
// stand, or where its room is pictured from.
class LightingVolumeRenderer
{
public:
    LightingVolumeRenderer(SelectionService& selection, EditorWideLinePipeline& wideLines,
                           ColoredVertexPipeline& lines);

    void DrawViewport(const FrameContext& frame, const EditorViewport& viewport,
                      const CameraRenderData& camera,
                      const EditorScene& scene);

private:
    SelectionService& Selection;
    EditorWideLinePipeline& WideLines;
    ColoredVertexPipeline& Lines;
};
