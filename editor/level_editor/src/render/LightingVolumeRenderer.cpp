#include "LightingVolumeRenderer.h"

#include "overlay/LightingVolumeStrokes.h"
#include "selection/SelectionService.h"

LightingVolumeRenderer::LightingVolumeRenderer(SelectionService& selection,
                                               EditorWideLinePipeline& wideLines,
                                               ColoredVertexPipeline& lines)
    : Selection(selection)
    , WideLines(wideLines)
    , Lines(lines)
{
}

void LightingVolumeRenderer::DrawViewport(const FrameContext& frame,
                                          const EditorViewport& viewport,
                                          const CameraRenderData& camera,
                                          const EditorScene& scene)
{
    const LightingVolumeStrokes strokes = StrokesOfLightingVolumes(scene, Selection.GetSelection());
    if (!strokes.Boxes.empty())
        WideLines.Submit(frame, viewport.Region(), camera, strokes.Boxes, /*onTop*/ false,
                         "LightingVolumeRenderer");
    if (!strokes.Marks.empty())
        Lines.Submit(frame, viewport.Region(), camera, strokes.Marks);
}
