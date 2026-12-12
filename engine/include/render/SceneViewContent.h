#pragma once

#include <graphics/RenderFeature.h>
#include <render/RenderViewFrame.h>

#include <cstdint>

// What recording one view's content added up to, for a host drawing several.
struct SceneViewDraws
{
    std::uint32_t QueueItems = 0;
    std::uint32_t DrawCalls = 0;
    std::uint32_t FlatSurfaces = 0;
};

// The part of a scene a MainColor feature draws, recorded for any view's record
// inside a scope the caller opened. The feature records the main view this way,
// and the linked view feature records each linked view through every content
// feature in their resolved MainColor order. docs/renderer/linked-views.md.
class ISceneViewContent
{
public:
    virtual ~ISceneViewContent() = default;
    virtual void RecordView(const RenderFrame& frame, const RenderViewFrame& view, SceneViewDraws& draws) = 0;
};
