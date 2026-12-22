#include <graphics/vulkan/RenderScope.h>

#include <volk.h>

namespace
{
VkRenderingAttachmentInfo MakeAttachment(const RenderScopeAttachment& attachment,
                                         VkImageLayout layout)
{
    VkRenderingAttachmentInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    info.imageView = attachment.View;
    info.imageLayout = layout;
    info.loadOp = attachment.LoadOp;
    info.storeOp = attachment.StoreOp;
    info.clearValue = attachment.Clear;
    return info;
}
} // namespace

void AttachDepthToRead(RenderScopeDesc& desc, const DepthToRead& depth)
{
    desc.Depth = { .View = depth.View, .LoadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .StoreOp = VK_ATTACHMENT_STORE_OP_NONE };
    desc.DepthFormat = depth.Format;
    desc.DepthUsage = depth.Usage;
    if (depth.StencilFormat == VK_FORMAT_UNDEFINED)
        return;
    desc.Stencil = desc.Depth;
    desc.StencilFormat = depth.StencilFormat;
}

DepthToRead DepthToReadOf(const FrameContext& frame)
{
    return { .View = frame.DepthView,
             .Format = frame.DepthFormat,
             .StencilFormat = frame.StencilFormat,
             .Usage = frame.DepthUsage };
}

FrameContext MakeScopeContext(const FrameContext& outer, const RenderScopeDesc& desc)
{
    // Copied from the outer context rather than default-constructed, so a field
    // added to FrameContext reaches nested passes without an edit here.
    FrameContext inner = outer;
    inner.TargetExtent = desc.Area.extent;
    inner.TargetFormat = desc.ColorFormat;
    inner.DepthView = desc.Depth.View;
    inner.DepthFormat = desc.DepthFormat;
    inner.DepthUsage = desc.DepthUsage;
    inner.StencilFormat = desc.StencilFormat;
    inner.Phase = desc.Phase;
    // A scissor is the scope's own: one set outside means nothing to this target.
    inner.Scissor = {};
    return inner;
}

RenderScope::RenderScope(const FrameContext& frame, const RenderScopeDesc& desc)
    : Cmd(frame.Cmd)
{
    const VkRenderingAttachmentInfo color =
        MakeAttachment(desc.Color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // A combined image is in one layout for both of its aspects.
    const VkImageLayout depthLayout = VulkanBarriers::DepthLayoutFor(desc.DepthUsage, desc.Stencil.IsPresent());
    const VkRenderingAttachmentInfo depth = MakeAttachment(desc.Depth, depthLayout);
    const VkRenderingAttachmentInfo stencil = MakeAttachment(desc.Stencil, depthLayout);

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = desc.Area;
    info.layerCount = 1;
    if (desc.Color.IsPresent())
    {
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &color;
    }
    if (desc.Depth.IsPresent())
        info.pDepthAttachment = &depth;
    if (desc.Stencil.IsPresent())
        info.pStencilAttachment = &stencil;

    vkCmdBeginRendering(Cmd, &info);

    Inner = MakeScopeContext(frame, desc);
}

RenderScope::~RenderScope()
{
    vkCmdEndRendering(Cmd);
}
