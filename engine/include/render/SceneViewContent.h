#pragma once

#include <graphics/RenderFeature.h>
#include <render/RenderViewFrame.h>

#include <cstddef>
#include <cstdint>

// What recording one view's content added up to, for a host drawing several.
struct SceneViewDraws
{
    std::uint32_t QueueItems = 0;
    std::uint32_t DrawCalls = 0;
    std::uint32_t FlatSurfaces = 0;
};

// Passed as `record` for a view that has none, one no other view of the frame shows.
inline constexpr std::size_t kNoRenderRecord = SIZE_MAX;

// The part of a scene one of its features draws, recorded for any view's record
// (`record`, kMainRenderView for the main view) inside a scope the caller opened.
// The feature records the main view this way, and the linked view feature each
// linked view, in the same order. docs/renderer/linked-views.md.
class ISceneViewContent
{
public:
    virtual ~ISceneViewContent() = default;
    virtual void RecordView(const RenderFrame& frame, std::size_t record, const RenderViewFrame& view,
                            SceneViewDraws& draws) = 0;
};
