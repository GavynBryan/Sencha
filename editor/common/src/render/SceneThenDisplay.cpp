#include "render/SceneThenDisplay.h"

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <graphics/vulkan/VulkanFormat.h>

void OrderViewDepthAccess(VkCommandBuffer cmd, VkImage depth, VkFormat format)
{
    const bool hasStencil = FormatHasStencil(format);
    VulkanBarriers::OrderDepth(cmd, depth, hasStencil, VulkanBarriers::DepthLayoutFor(DepthUse::Attachment, hasStencil),
                               DepthUse::Attachment);
}

void RecordSceneThenDisplay(const FrameContext& frame, const SceneDisplayTargets& targets, VkClearColorValue clear,
                            OutputTransformPass& output, const OutputTransformParams& params,
                            const std::function<void(const FrameContext&)>& drawScene,
                            const std::function<void(const FrameContext&)>& drawBetween,
                            const std::function<void(const FrameContext&)>& drawDisplay, ScenePostState* post)
{
    const RenderTargetView& displayTarget = targets.Display;
    RenderTargetSession displaySession(frame.Cmd, displayTarget);
    if (!drawScene)
    {
        // Nothing emits light, so there is nothing to transform: the display clears.
        RenderScopeDesc desc{};
        desc.Area.extent = displayTarget.Extent;
        desc.ColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
        desc.DepthFormat = displayTarget.DepthFormat;
        desc.Phase = RenderPhase::Offscreen;
        desc.Color.View = displayTarget.ColorView;
        desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        desc.Color.Clear.color = clear;
        desc.Depth.View = displayTarget.DepthView;
        desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        desc.Depth.Clear.depthStencil = kClearToFarPlane;
        {
            const RenderScope display(frame, desc);
            drawDisplay(display.Context());
        }
        displaySession.End();
        return;
    }

    RenderScopeDesc desc{};
    desc.Area.extent = displayTarget.Extent;
    desc.ColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    desc.DepthFormat = displayTarget.DepthFormat;
    desc.Phase = RenderPhase::Offscreen;
    desc.Depth.View = displayTarget.DepthView;

    {
        RenderTargetSession sceneSession(frame.Cmd, targets.Scene);
        desc.Color.View = targets.Scene.ColorView;
        desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        desc.Color.Clear.color = clear;
        desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        desc.Depth.Clear.depthStencil = kClearToFarPlane;
        const RenderScope scene(frame, desc);
        drawScene(scene.Context());
    }

    OrderViewDepthAccess(frame.Cmd, displayTarget.DepthImage, displayTarget.DepthFormat);
    if (drawBetween)
    {
        FrameContext between = frame;
        between.SceneColorBindless = targets.Scene.BindlessIndex;
        between.SceneExtent = displayTarget.Extent;
        between.ScenePost = post;
        between.DepthView = displayTarget.DepthView;
        between.DepthFormat = displayTarget.DepthFormat;
        between.StencilFormat = FormatHasStencil(displayTarget.DepthFormat) ? displayTarget.DepthFormat : VK_FORMAT_UNDEFINED;
        drawBetween(between);
        OrderViewDepthAccess(frame.Cmd, displayTarget.DepthImage, displayTarget.DepthFormat);
    }

    {
        desc.Color.View = displayTarget.ColorView;
        desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        const RenderScope display(frame, desc);
        FrameContext context = display.Context();
        context.SceneColorBindless = targets.Scene.BindlessIndex;
        context.SceneExtent = displayTarget.Extent;
        context.ScenePost = post;
        output.Draw(context, params);
        drawDisplay(context);
    }
    displaySession.End();
}
