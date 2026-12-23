#pragma once

#include "render/EditorWideLinePipeline.h"
#include "selection/SelectableRef.h"

#include <graphics/vulkan/ColoredVertexPipelines.h>

#include <span>
#include <vector>

class EditorScene;

struct LightingVolumeStrokes
{
    std::vector<EditorLineSegment> Boxes;
    // Pairs of ends. The probes and the capture points of what is selected.
    std::vector<ColoredVertex> Marks;
};

// Boxes are not turned or scaled by their entity, as neither the cook nor the renderer turns them.
[[nodiscard]] LightingVolumeStrokes StrokesOfLightingVolumes(const EditorScene& scene,
                                                             std::span<const SelectableRef> selection);
