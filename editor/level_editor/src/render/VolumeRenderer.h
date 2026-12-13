#pragma once

#include "viewport/EditorViewport.h"

#include <graphics/vulkan/ColoredVertexPipelines.h>

#include <graphics/vulkan/Renderer.h>

#include <vector>

class BrushDrawSet;
class EditorScene;
class EditorInstancedFillPipeline;
class EditorInstancedLinePipeline;

// Volume brushes from the retained draw set: a translucent fill that walls
// occlude and that hides nothing behind it, and their edges. Volumes are air,
// so this is the only way they are drawn. A cutter is drawn in the cutter
// colours, its edge in the problem colour when a cut it takes part in fails. A
// volume whose entity carries a component declaring a volume tint
// (EditorVisual) is drawn in that tint. `scene` is where the draw set's
// entities live, or null for none. Without `showCutters`, cutters are not
// drawn; they still cut.
class VolumeRenderer
{
public:
    VolumeRenderer(EditorInstancedFillPipeline& fill, EditorInstancedLinePipeline& lines);

    void DrawViewport(const FrameContext& frame, const EditorViewport& viewport,
                      const CameraRenderData& camera, const BrushDrawSet& draws,
                      const EditorScene* scene = nullptr, bool showCutters = true);

private:
    EditorInstancedFillPipeline& Fill;
    EditorInstancedLinePipeline& Lines;
    std::vector<ColoredVertex> Scratch;
};
