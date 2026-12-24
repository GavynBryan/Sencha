#pragma once

#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>

#include <functional>

// A view of the scene drawn into a target of its own, in exactly the formats of the main scene
// scope, so every pipeline compiled for the scene serves it. `sceneFormats` is SceneScopeFormats.

// A colour and depth target such a view is drawn into and read from within the frame.
[[nodiscard]] RenderTargetDesc MakeSceneViewTargetDesc(const FrameContext& sceneFormats, const char* debugName);

// Opened and cleared over `area` alone, so the clear costs what the view draws.
[[nodiscard]] RenderScopeDesc MakeSceneViewScopeDesc(const RenderTargetView& target, const FrameContext& sceneFormats,
                                                     const VkRect2D& area);
// What the passes inside `scope`, opened from `desc`, draw with: the whole target's
// extent, so the view lines up with it, and the scope's area as their scissor.
[[nodiscard]] FrameContext MakeSceneViewPassContext(const FrameContext& scope, const RenderScopeDesc& desc,
                                                    VkExtent2D targetExtent);

// Records `draw` over `area` of `target`, and leaves the colour readable.
void RecordSceneView(const FrameContext& frame, const RenderTargetView& target, const FrameContext& sceneFormats,
                     const VkRect2D& area, const std::function<void(const FrameContext&)>& draw);
