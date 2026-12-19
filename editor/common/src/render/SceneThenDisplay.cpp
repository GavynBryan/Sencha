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

namespace
{
// A scope over all of the view, with the view's depth bound and loaded.
RenderScopeDesc ViewScope(const RenderTargetView& display, VkImageView color, VkAttachmentLoadOp colorLoad)
{
    RenderScopeDesc desc{};
    desc.Area.extent = display.Extent;
    desc.ColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    desc.DepthFormat = display.DepthFormat;
    desc.Phase = RenderPhase::Offscreen;
    desc.Color.View = color;
    desc.Color.LoadOp = colorLoad;
    desc.Depth.View = display.DepthView;
    desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    desc.Depth.Clear.depthStencil = kClearToFarPlane;
    return desc;
}

// The first scope over a view: its colour cleared to `clear` and its depth to the far plane.
RenderScopeDesc ClearingViewScope(const RenderTargetView& display, VkImageView color, VkClearColorValue clear)
{
    RenderScopeDesc desc = ViewScope(display, color, VK_ATTACHMENT_LOAD_OP_CLEAR);
    desc.Color.Clear.color = clear;
    desc.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    return desc;
}

// `frame` with the view's depth as the scopes before it left it, laid out for `use`.
FrameContext WithViewDepth(const FrameContext& frame, const RenderTargetView& display, DepthUse use)
{
    FrameContext context = frame;
    context.DepthUsage = use;
    context.DepthView = display.DepthView;
    context.DepthFormat = display.DepthFormat;
    context.StencilFormat = FormatHasStencil(display.DepthFormat) ? display.DepthFormat : VK_FORMAT_UNDEFINED;
    context.SceneDepthBindless = use == DepthUse::ReadOnly ? display.DepthBindlessIndex : UINT32_MAX;
    return context;
}

void LayOutViewDepth(VkCommandBuffer cmd, const RenderTargetView& display, DepthUse from, DepthUse to)
{
    const bool hasStencil = FormatHasStencil(display.DepthFormat);
    VulkanBarriers::OrderDepth(cmd, display.DepthImage, hasStencil, VulkanBarriers::DepthLayoutFor(from, hasStencil), to);
}

// Leaves the depth ready for the next scope to draw against.
void RecordScene(const FrameContext& frame, const SceneDisplayTargets& targets, VkClearColorValue clear,
                 const ViewDraws& draws)
{
    const RenderTargetView& display = targets.Display;
    RenderTargetSession session(frame.Cmd, targets.Scene);
    {
        RenderScopeDesc desc = ClearingViewScope(display, targets.Scene.ColorView, clear);
        desc.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        const RenderScope scene(frame, desc);
        draws.Scene(scene.Context());
    }
    if (!draws.OverSceneDepth)
    {
        LayOutViewDepth(frame.Cmd, display, DepthUse::Attachment, DepthUse::Attachment);
        return;
    }

    VulkanBarriers::OrderColorAttachment(frame.Cmd, targets.Scene.ColorImage);
    LayOutViewDepth(frame.Cmd, display, DepthUse::Attachment, DepthUse::ReadOnly);
    {
        const FrameContext reading = WithViewDepth(frame, display, DepthUse::ReadOnly);
        RenderScopeDesc desc = ViewScope(display, targets.Scene.ColorView, VK_ATTACHMENT_LOAD_OP_LOAD);
        AttachDepthToRead(desc, DepthToReadOf(reading));
        const RenderScope over(reading, desc);
        draws.OverSceneDepth(over.Context());
    }
    LayOutViewDepth(frame.Cmd, display, DepthUse::ReadOnly, DepthUse::Attachment);
}
} // namespace

void RecordSceneThenDisplay(const FrameContext& frame, const SceneDisplayTargets& targets, VkClearColorValue clear,
                            OutputTransformPass& output, const OutputTransformParams& params, const ViewDraws& draws)
{
    const RenderTargetView& display = targets.Display;
    RenderTargetSession displaySession(frame.Cmd, display);
    if (!draws.Scene)
    {
        // Nothing emits light, so there is nothing to transform: the display clears.
        {
            const RenderScope scope(frame, ClearingViewScope(display, display.ColorView, clear));
            draws.Display(scope.Context());
        }
        displaySession.End();
        return;
    }

    RecordScene(frame, targets, clear, draws);

    const auto withScene = [&](const FrameContext& context) {
        FrameContext result = context;
        result.SceneColorBindless = targets.Scene.BindlessIndex;
        result.SceneExtent = display.Extent;
        result.ScenePost = draws.Post;
        return result;
    };
    if (draws.PostEffects)
    {
        draws.PostEffects(withScene(WithViewDepth(frame, display, DepthUse::Attachment)));
        OrderViewDepthAccess(frame.Cmd, display.DepthImage, display.DepthFormat);
    }

    {
        const RenderScope scope(frame, ViewScope(display, display.ColorView, VK_ATTACHMENT_LOAD_OP_DONT_CARE));
        const FrameContext context = withScene(scope.Context());
        output.Draw(context, params);
        draws.Display(context);
    }
    displaySession.End();
}
