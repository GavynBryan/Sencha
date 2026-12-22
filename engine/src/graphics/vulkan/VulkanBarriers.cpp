#include <graphics/vulkan/VulkanBarriers.h>

#include <volk.h>

namespace VulkanBarriers
{
    void TransitionImage(VkCommandBuffer commandBuffer, const ImageTransition& transition)
    {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = transition.SrcStage;
        barrier.srcAccessMask = transition.SrcAccess;
        barrier.dstStageMask = transition.DstStage;
        barrier.dstAccessMask = transition.DstAccess;
        barrier.oldLayout = transition.OldLayout;
        barrier.newLayout = transition.NewLayout;
        barrier.srcQueueFamilyIndex = transition.SrcQueueFamily;
        barrier.dstQueueFamilyIndex = transition.DstQueueFamily;
        barrier.image = transition.Image;
        barrier.subresourceRange.aspectMask = transition.AspectMask;
        barrier.subresourceRange.baseMipLevel = transition.BaseMipLevel;
        barrier.subresourceRange.levelCount = transition.LevelCount;
        barrier.subresourceRange.baseArrayLayer = transition.BaseArrayLayer;
        barrier.subresourceRange.layerCount = transition.LayerCount;

        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;

        vkCmdPipelineBarrier2(commandBuffer, &dependency);
    }

    void TransitionForClear(VkCommandBuffer commandBuffer,
                            VkImage image,
                            VkImageLayout oldLayout)
    {
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = oldLayout;
        t.NewLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        t.SrcStage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        t.SrcAccess = 0;
        t.DstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        TransitionImage(commandBuffer, t);
    }

    void TransitionForPresent(VkCommandBuffer commandBuffer,
                              VkImage image,
                              VkImageLayout oldLayout)
    {
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = oldLayout;
        t.NewLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        t.SrcStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        t.SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        t.DstAccess = 0;
        TransitionImage(commandBuffer, t);
    }

    void TransitionForColorAttachment(VkCommandBuffer commandBuffer,
                                      VkImage image,
                                      VkImageLayout oldLayout)
    {
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = oldLayout;
        t.NewLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        t.SrcStage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        t.SrcAccess = 0;
        t.DstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        TransitionImage(commandBuffer, t);
    }

    void TransitionFromColorAttachmentToPresent(VkCommandBuffer commandBuffer, VkImage image)
    {
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        t.NewLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        t.SrcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        t.SrcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        t.DstAccess = 0;
        TransitionImage(commandBuffer, t);
    }

    void OrderColorAttachment(VkCommandBuffer commandBuffer, VkImage image)
    {
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        t.NewLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        t.SrcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        t.DstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        t.SrcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        t.DstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        TransitionImage(commandBuffer, t);
    }

    VkImageLayout DepthLayoutFor(DepthUse use, bool hasStencil)
    {
        if (use == DepthUse::ReadOnly)
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        return hasStencil ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    }

    void OrderDepth(VkCommandBuffer commandBuffer, VkImage image, bool hasStencil, VkImageLayout oldLayout,
                    DepthUse next)
    {
        constexpr VkPipelineStageFlags2 kTests =
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        const bool wasSampled = oldLayout == DepthLayoutFor(DepthUse::ReadOnly, hasStencil);
        ImageTransition t{};
        t.Image = image;
        t.OldLayout = oldLayout;
        t.NewLayout = DepthLayoutFor(next, hasStencil);
        t.SrcStage = wasSampled ? kTests | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : kTests;
        t.SrcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        t.DstStage = kTests;
        t.DstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        if (next == DepthUse::ReadOnly)
        {
            t.DstStage |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            t.DstAccess |= VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        }
        else
        {
            t.DstAccess |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }
        t.AspectMask = hasStencil ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) : VK_IMAGE_ASPECT_DEPTH_BIT;
        TransitionImage(commandBuffer, t);
    }
}
