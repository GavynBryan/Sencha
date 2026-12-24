#include <graphics/vulkan/SceneViewScope.h>

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/RenderTargetSession.h>

RenderTargetDesc MakeSceneViewTargetDesc(const FrameContext& sceneFormats, const char* debugName)
{
    RenderTargetDesc desc{};
    desc.ColorFormat = sceneFormats.TargetFormat;
    desc.DepthFormat = sceneFormats.DepthFormat;
    desc.Read = RenderTargetRead::Sampled;
    desc.DebugName = debugName;
    desc.Lifetime = RenderTargetLifetime::WithinFrame;
    return desc;
}

RenderScopeDesc MakeSceneViewScopeDesc(const RenderTargetView& target, const FrameContext& sceneFormats,
                                       const VkRect2D& area)
{
    RenderScopeDesc desc{};
    desc.Area = area;
    desc.Color = { target.ColorView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, kSceneClear };
    VkClearValue depthClear{};
    depthClear.depthStencil = kClearToFarPlane;
    desc.Depth = { target.DepthView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE, depthClear };
    if (sceneFormats.StencilFormat != VK_FORMAT_UNDEFINED)
    {
        desc.Stencil = { target.DepthView, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE, depthClear };
        desc.StencilFormat = sceneFormats.StencilFormat;
    }
    desc.ColorFormat = sceneFormats.TargetFormat;
    desc.DepthFormat = sceneFormats.DepthFormat;
    desc.Phase = RenderPhase::Offscreen;
    return desc;
}

FrameContext MakeSceneViewPassContext(const FrameContext& scope, const RenderScopeDesc& desc, VkExtent2D targetExtent)
{
    FrameContext passes = scope;
    passes.Scissor = desc.Area;
    passes.TargetExtent = targetExtent;
    return passes;
}

void RecordSceneView(const FrameContext& frame, const RenderTargetView& target, const FrameContext& sceneFormats,
                     const VkRect2D& area, const std::function<void(const FrameContext&)>& draw)
{
    RenderTargetSession session(frame.Cmd, target);
    {
        const RenderScopeDesc desc = MakeSceneViewScopeDesc(target, sceneFormats, area);
        const RenderScope scope(frame, desc);
        draw(MakeSceneViewPassContext(scope.Context(), desc, target.Extent));
    }
    session.End();
}
