#pragma once

#include <graphics/vulkan/OutputTransformPass.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <render/OutputTransformParams.h>

#include <functional>

// The targets one editor view draws into. The scene target holds scene-referred
// light for the output pass; the display target is what the UI samples, and its
// depth is the view's.
struct SceneDisplayTargets
{
    RenderTargetView Scene;
    RenderTargetView Display;
};

// Orders a later scope's use of a view's depth after the last scope's writes to it,
// with the layout unchanged. A load or store op of DONT_CARE still counts as a write.
void OrderViewDepthAccess(VkCommandBuffer cmd, VkImage depth, VkFormat format);

using ViewDrawFn = std::function<void(const FrameContext&)>;

// What one view draws, in this order. All but `Display` may be empty.
struct ViewDraws
{
    // Scene-referred light, into the scene target. Empty for a view with no scene: the
    // display clears and only `Display` runs.
    ViewDrawFn Scene;
    // Over the finished scene, with its depth readable and not writable. Set only when
    // something here samples that depth, since it costs a scope of its own.
    ViewDrawFn OverSceneDepth;
    // Outside any scope, with the scene's colour, depth and `Post` in its frame.
    ViewDrawFn PostEffects;
    // Over the output pass's result, in display-referred linear light, against the scene's depth.
    ViewDrawFn Display;
    ScenePostState* Post = nullptr;
};

// The one path an editor view renders through, so none can skip the output pass. The
// display target ends readable.
void RecordSceneThenDisplay(const FrameContext& frame, const SceneDisplayTargets& targets, VkClearColorValue clear,
                            OutputTransformPass& output, const OutputTransformParams& params, const ViewDraws& draws);
