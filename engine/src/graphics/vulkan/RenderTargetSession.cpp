#include <graphics/vulkan/RenderTargetSession.h>

#include <volk.h>

#include <graphics/vulkan/RenderTargetStore.h>

#include <graphics/vulkan/VulkanFormat.h>

#include <graphics/vulkan/VulkanBarriers.h>

#include <cassert>
#include <optional>

namespace
{
void TransitionColor(VkCommandBuffer cmd, VkImage image,
                     VkImageLayout oldLayout, VkImageLayout newLayout,
                     VkPipelineStageFlags2 srcStage, VkPipelineStageFlags2 dstStage,
                     VkAccessFlags2 srcAccess, VkAccessFlags2 dstAccess)
{
    VulkanBarriers::ImageTransition transition{};
    transition.Image = image;
    transition.OldLayout = oldLayout;
    transition.NewLayout = newLayout;
    transition.SrcStage = srcStage;
    transition.DstStage = dstStage;
    transition.SrcAccess = srcAccess;
    transition.DstAccess = dstAccess;
    transition.AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    VulkanBarriers::TransitionImage(cmd, transition);
}

// Whatever the color plane held -- UNDEFINED on first use, SHADER_READ from
// when it was last sampled -- into a color attachment.
void BeginColor(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkPipelineStageFlags2 readers)
{
    TransitionColor(cmd, image, oldLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    readers,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    // Read too: a pass compositing over the target loads it.
                    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

// Depth is cleared and discarded each pass, so its prior contents never matter
// and UNDEFINED is the honest source layout.
void BeginDepth(VkCommandBuffer cmd, VkImage depth, VkFormat depthFormat)
{
    if (depth == VK_NULL_HANDLE)
        return;
    VulkanBarriers::ImageTransition transition{};
    transition.Image = depth;
    transition.OldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    const bool hasStencil = FormatHasStencil(depthFormat);
    transition.NewLayout = VulkanBarriers::DepthLayoutFor(DepthUse::Attachment, hasStencil);
    transition.SrcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                        | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    transition.DstStage = transition.SrcStage;
    transition.SrcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.DstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                         | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    transition.AspectMask = hasStencil
        ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
        : VK_IMAGE_ASPECT_DEPTH_BIT;
    VulkanBarriers::TransitionImage(cmd, transition);
}
} // namespace

RenderTargetSession::RenderTargetSession(VkCommandBuffer cmd, const RenderTargetView& target,
                                         RenderTargetPlanes planes)
    : Cmd(cmd)
    , Color(target.ColorImage)
    , Store(target.Store)
    , Id(target.Id)
    , Readers(target.Readers)
{
    const std::optional<RenderTargetAccess> last =
        Store != nullptr ? Store->ColorAccessOf(Id) : std::optional<RenderTargetAccess>{};
    assert(last.has_value() && "a session opens on a view acquired this frame");
    if (Cmd == VK_NULL_HANDLE || Color == VK_NULL_HANDLE || !last.has_value())
    {
        Ended = true;
        return;
    }
    if (target.Lifetime == RenderTargetLifetime::WithinFrame)
        VulkanBarriers::TransitionImage(Cmd, WithinFrameWriteBarrier(Color, *last));
    else
        BeginColor(Cmd, Color, last->Layout, Readers);
    if (planes == RenderTargetPlanes::ColourAndDepth)
        BeginDepth(Cmd, target.DepthImage, target.DepthFormat);
}

void RenderTargetSession::End()
{
    if (Ended)
        return;
    Ended = true;
    VulkanBarriers::TransitionImage(Cmd, WithinFrameReadBarrier(Color, Readers));
    Store->CommitColorAccess(Id, AccessAfterWithinFrameRead(Readers));
}

void CopyColor(VkCommandBuffer cmd, const RenderTargetView& source, const RenderTargetView& copy)
{
    const std::optional<RenderTargetAccess> last =
        copy.Store != nullptr ? copy.Store->ColorAccessOf(copy.Id) : std::optional<RenderTargetAccess>{};
    assert(last.has_value() && "a copy is into a view acquired this frame");
    if (!last.has_value())
        return;

    TransitionColor(cmd, source.ColorImage,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    TransitionColor(cmd, copy.ColorImage,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    last->Stage, VK_PIPELINE_STAGE_2_COPY_BIT,
                    last->Access, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkImageCopy whole{};
    whole.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    whole.srcSubresource.layerCount = 1;
    whole.dstSubresource = whole.srcSubresource;
    whole.extent = { source.Extent.width, source.Extent.height, 1 };
    vkCmdCopyImage(cmd, source.ColorImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   copy.ColorImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);

    TransitionColor(cmd, source.ColorImage,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COPY_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_NONE, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    TransitionColor(cmd, copy.ColorImage,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COPY_BIT, copy.Readers,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    copy.Store->CommitColorAccess(copy.Id, AccessAfterWithinFrameRead(copy.Readers));
}
